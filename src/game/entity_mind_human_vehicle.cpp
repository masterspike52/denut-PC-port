#include "game/entity_mind_human.h"

#include <algorithm>
#include <cmath>

#include "core/caff.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "game/actor_drone.h"
#include "game/avatar_navigation.h"
#include "game/avatar_projectile.h"
#include "game/camera_modes.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/entity_mind_common.h"
#include "game/entity_mind_drive.h"
#include "game/entity_mind_navigation.h"
#include "game/entity_strategy.h"
#include "game/level_shapes.h"
#include "game/script_conditions.h"
#include "game/state_common.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_block_weapons.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_path.h"

// The human mind's goals at the wheel, on the way to a vehicle and at its weapon.

using actor_state::Flag;
using camera_modes::Clamp;
using camera_modes::Scale;
using entity_mind::Destination;
using entity_mind::Flat;
using entity_mind::LoadVec;
using entity_mind::PushStick;
using entity_mind::StoreVec;
using entity_mind::WriteSample;
using entity_strategy::AddScaled;
using entity_strategy::CountDown;
using entity_strategy::DistanceSq;
using entity_strategy::Dot3;
using entity_strategy::Sub;

namespace
{
constexpr float kPathEnd = 0.999f;      // where along its segment a block's point is put as it joins a path
constexpr float kToMetres = 0.4470278f; // from miles an hour
constexpr Vec4 kUp{0.0f, 1.0f, 0.0f, 0.0f};

// What DriveAtTarget does, among its parameters at 0x20.
constexpr int32_t kChaseFollow = 0; // stays on the path
constexpr int32_t kChaseRam = 1;    // drives straight at the target
constexpr int32_t kChaseAhead = 2;
constexpr int32_t kChaseBackOff = 4; // lets it get away again

float GoalFloat(ActorGoal* goal, uint32_t offset)
{
    return ActorGoal_Param<float>(goal, offset);
}

int32_t GoalInt(ActorGoal* goal, uint32_t offset)
{
    return ActorGoal_Param<int32_t>(goal, offset);
}

// Whether something of the entity's touches a body of the other's.
bool Touches(const Entity* entity, const Entity* other)
{
    const auto* const end = InlineArray_End<CollisionContactRecord>(entity->collisionInfo.records);
    for (const auto* record = InlineArray_Begin<CollisionContactRecord>(entity->collisionInfo.records); record < end; ++record)
    {
        if (record->otherEntity == other)
            return true;
    }
    return false;
}

// The path the target's own mind drives on.
WorldPath* PathOf(const TargetBox* target)
{
    return !target->kind && target->entity->mind ? target->entity->mind->path : nullptr;
}

// Straight at the point in whatever it drives.
void DriveStraight(Entity_AC4* mind, const Vec4* point, MindDrive* drive, float limit)
{
    const EntityAC8* const body = mind->entity->body;
    if (Flag(body, kActorBodyFlagIsInVehicle))
        entityMindHuman_shared_82539D90(mind, point, drive, limit);
    else if (Flag(body, kActorBodyFlagIsInBuggy))
        entityMindHuman_shared_82539340(mind, point, drive, limit, 1);
    else
        entityMindHuman_Slot7_helper_82539640(mind, point, drive, limit);
}

void DriveOnPath(Entity_AC4* mind, WorldPath* path, MindDrive* drive, float limit)
{
    constexpr float kOffPath = 10.0f;
    if (Flag(mind->entity->body, kActorBodyFlagIsInVehicle))
        entityMindHuman_util_822384D8(mind, path, mind->pathFollower, drive, limit, kOffPath, nullptr);
    else
        entityMindHuman_shared(mind, mind->pathFollower, drive, limit);
}

// Puts the block at the start of the segment, as one that has crossed the path's first point.
void PlaceOnSegment(WorldPathFollower* block, WorldPathSegment* segment)
{
    block->aimFraction = kPathEnd;
    block->hasStarted = 1;
    block->segment = segment;
    block->lastFoundSegment = segment;
    block->aimSegment = segment;
    block->distance = segment->startDistance;
    block->aimPoint = segment->endPoint->position;
}

// An agent of its own for the entity, as avatar_Init makes them.
Entity_9B0* NewNavigation(Entity* entity)
{
    constexpr int32_t kNavigationActor = 3;
    constexpr int32_t kStepReachSquared = 250000;
    auto* const navigation = static_cast<Entity_9B0*>(Mem_AllocZeroed(sizeof(Entity_9B0)));
    navigation->entity = entity;
    auto* const holder = static_cast<NavigationHolder*>(Mem_AllocZeroed(sizeof(NavigationHolder)));
    holder->walk = static_cast<NavigationWalk*>(Mem_AllocZeroed(sizeof(NavigationWalk)));
    holder->walk->stepReachSquared = kStepReachSquared;
    holder->kind = kNavigationActor;
    navigation->holder = holder;
    navigation->findQueryIndex = -1;
    navigation->stepQueryIndex = -1;
    navigation->unk14 = 1.0f;
    return navigation;
}

// The angles a path's point or, without its own, the direction gives.
void PathAngles(const WorldPathPoint* point, const Vec4& direction, float* out)
{
    out[2] = 0.0f;
    if (point->usesAngles)
        std::copy(point->angles, point->angles + 3, out);
    else
        Vector3_ToPitchYaw(&out[0], &out[1], direction);
}

// The angle a whole turn on when that's nearer to the one before it.
float Unwrap(float angle, float before)
{
    const float gap = before - angle;
    const float turned = gap >= 0.0f ? angle + entity_mind::kTwoPi : angle - entity_mind::kTwoPi;
    return std::fabs(gap) > std::fabs(before - turned) ? turned : angle;
}

// A uniform cubic B-spline from a toward b, before and after the ones on either side.
float SplineAngle(float before, float a, float b, float after, float t)
{
    constexpr float kSixth = 0.16666667f;
    b = Unwrap(b, a);
    after = Unwrap(after, b);
    before = Unwrap(before, after);
    const float cubic = after * kSixth + (a * 0.5f - b * 0.5f) - before * kSixth;
    const float square = before * 0.5f - a + b * 0.5f;
    const float linear = b * 0.5f - before * 0.5f;
    const float constant = a * 0.6666667f + b * kSixth + before * kSixth;
    return ((cubic * t + square) * t + linear) * t + constant;
}

// The projectile the weapon fires next, whose speed and weight its aim goes by.
const AvatarProjectile* NextProjectile(const VehicleBlock* seat)
{
    return static_cast<const AvatarProjectile*>(seat->remoteProjectiles[0]);
}
} // namespace

// 0x824375B8. Drives on the target's own path, and off it at the target as it comes close.
int32_t entityMindHuman_Slot7_helper_824375B8(Entity_AC4* mind, ActorGoal* goal)
{
    constexpr float kClose = 20.0f;
    constexpr float kTooFar = -60.0f; // it's this far past the target
    constexpr float kRamLimit = 200.0f;
    constexpr float kBackOffLimit = 20.0f;
    constexpr float kTouchTime = 2.5f;
    Entity* const entity = mind->entity;
    const TargetBox* const target = mind->target;
    if (!target)
        return kActorGoalFailed;
    const Vec4 aim = entity_strategy::BoxMiddle(target);
    const Entity* const vehicle = Common_util_822179F0(entity);
    if (!vehicle)
        return kActorGoalFailed;
    auto* const drive = &ActorGoal_Param<MindDrive>(goal, 0x28);
    uint32_t& targetBlock = ActorGoal_Param<uint32_t>(goal, 0x1C);
    if (!mind->path)
    {
        if (WorldPath* const path = PathOf(target))
        {
            Common_util_8227E2C0(mind, path);
            WorldPathFollower* const* const end = InlineArray_End<WorldPathFollower*>(path->followers);
            WorldPathFollower* const* entry = InlineArray_Begin<WorldPathFollower*>(path->followers);
            while (entry < end && (*entry)->entity != target->entity)
                ++entry;
            if (entry >= end)
                return kActorGoalFailed;
            targetBlock = Caff_Address(*entry);
            PlaceOnSegment(mind->pathFollower, (*entry)->segment);
        }
    }
    if (!PathOf(target))
    {
        DriveStraight(mind, &aim, drive, 0.0f);
        return kActorGoalRunning;
    }
    if (!targetBlock || !mind->pathFollower)
        return kActorGoalFailed;

    WorldPath* const path = mind->path;
    const float gap =
        reinterpret_cast<const WorldPathFollower*>(Caff_Pointer(targetBlock))->distance - mind->pathFollower->distance;
    int32_t& began = ActorGoal_Param<int32_t>(goal, 0xB0);
    if (!began)
    {
        if (gap < kClose)
            return kActorGoalRunning;
        began = 1;
    }
    int32_t& state = ActorGoal_Param<int32_t>(goal, 0x20);
    float& time = ActorGoal_Param<float>(goal, 0x24);
    const auto touchesTarget = [&] {
        const Entity* const parent = Common_util_822179F0(target->entity);
        return Touches(vehicle, parent ? parent : target->entity);
    };
    switch (state)
    {
    case kChaseFollow:
        DriveOnPath(mind, path, drive, 0.0f);
        if (gap < kClose)
            state = kChaseRam;
        break;
    case kChaseRam:
        DriveStraight(mind, &aim, drive, kRamLimit);
        if (gap < kTooFar || CountDown(&time, entity->frameTime))
        {
            time = 0.0f;
            state = kChaseBackOff;
        }
        else if (gap > kClose)
        {
            time = 0.0f;
            state = kChaseFollow;
        }
        else if (time == 0.0f && touchesTarget())
        {
            time = kTouchTime;
        }
        break;
    case kChaseAhead:
        DriveOnPath(mind, path, drive, 0.0f);
        if (gap < 0.0f)
            state = kChaseRam;
        break;
    case kChaseBackOff:
        CountDown(&time, entity->frameTime);
        if (time > 0.0f || touchesTarget())
        {
            PadSample& sample = WriteSample(entity->pad);
            sample.leftX = 0.0f;
            sample.leftY = 0.0f;
            sample.rightTrigger = 0.0f;
            sample.leftTrigger = 1.0f;
            if (time == 0.0f)
                time = 1.0f;
        }
        else
        {
            DriveOnPath(mind, path, drive, kBackOffLimit);
        }
        if (gap > kClose)
            state = kChaseFollow;
        break;
    default:
        break;
    }
    return kActorGoalRunning;
}

// 0x82437E18
void entityMindHuman_Slot7_helper_82437E18(const Entity_AC4* mind, ActorGoal* goal, WorldPathFollower* block)
{
    const float dt = mind->entity->frameTime;
    float& across = ActorGoal_Param<float>(goal, 0xB0);
    float& up = ActorGoal_Param<float>(goal, 0xB4);
    float& height = ActorGoal_Param<float>(goal, 0xB8);
    float& time = ActorGoal_Param<float>(goal, 0xBC);
    if (CountDown(&time, dt))
    {
        across = actor_state::Random() * GoalFloat(goal, 0x24);
        up = actor_state::Random() * GoalFloat(goal, 0x20);
        time = actor_state::Random() * 2.0f + 3.0f;
    }
    const float acrossStep = Clamp(across - block->levelPathBlend, -dt, dt);
    height += Clamp(up - height, -dt, dt);
    block->levelPathBlend += acrossStep;
}

// 0x82437B80
int32_t entityMindHuman_Slot7_helper_82437B80(Entity_AC4* mind, ActorGoal* goal)
{
    if (!mind->pathFollower)
        return kActorGoalFailed;
    const Vec4 point = mind->pathFollower->aimPoint;
    Vec4 way = Sub(point, mind->entity->position);
    if (GoalInt(goal, 0x20))
        way = Flat(way);
    const float near = GoalFloat(goal, 0x1C);
    if (Dot3(way, way) < near * near)
        return kActorGoalDone;
    return entityMindHuman_shared_82539340(mind, &point, &ActorGoal_Param<MindDrive>(goal, 0x24),
                                           GoalFloat(goal, 0x18), 1);
}

// 0x82437AD8
int32_t entityMindHuman_Slot7_helper_82437AD8(Entity_AC4* mind, ActorGoal* goal)
{
    const Vec4 point = Destination(mind);
    Vec4 way = Sub(point, mind->entity->position);
    if (GoalInt(goal, 0x20))
        way = Flat(way);
    const float near = GoalFloat(goal, 0x1C);
    if (Dot3(way, way) < near * near)
        return kActorGoalDone;
    return entityMindHuman_shared_82539340(mind, &point, &ActorGoal_Param<MindDrive>(goal, 0x24),
                                           GoalFloat(goal, 0x18), 1);
}

// 0x82437C38
int32_t entityMindHuman_Slot7_helper_82437C38(Entity_AC4* mind, ActorGoal* goal)
{
    const TargetBox* const target = mind->target;
    if (!target)
        return kActorGoalDone;
    const Entity* const entity = mind->entity;
    Vec4 point = target->shape.base;
    if (GoalFloat(goal, 0x20) > 0.0f)
        point = AddScaled(point, Flat(target->velocity), GoalFloat(goal, 0x20));
    const int32_t result = entityMindHuman_shared_82539340(mind, &point, &ActorGoal_Param<MindDrive>(goal, 0x38),
                                                           GoalFloat(goal, 0x18), 0);
    if (GoalInt(goal, 0x34))
    {
        const Entity* const parent = Common_util_822179F0(target->entity);
        if (Touches(entity, target->entity) || (parent && Touches(entity, parent)))
            return kActorGoalDone;
        if (entity->buggy && entity->buggy->isDriverDoneTurning)
            return kActorGoalDone;
    }
    Vec4 way = Sub(point, entity->position);
    if (GoalInt(goal, 0x24))
        way = Flat(way);
    const float distanceSq = Dot3(way, way);
    const float near = GoalFloat(goal, 0x1C);
    if (distanceSq <= near * near)
    {
        if (!GoalInt(goal, 0x28))
            return kActorGoalDone;
        PadSample& sample = WriteSample(entity->pad);
        sample.rightTrigger = 0.0f;
        sample.leftTrigger = 0.0f;
        return result;
    }
    const float far = GoalFloat(goal, 0x30);
    if (GoalInt(goal, 0x2C) && distanceSq > far * far)
        return kActorGoalDone;
    return result;
}

// 0x82437F80
int32_t entityMindHuman_Slot7_helper_82437F80(Entity_AC4* mind, ActorGoal* goal)
{
    const Vec4 point = Destination(mind);
    const Vec4 way = Flat(Sub(point, mind->entity->position));
    const float near = GoalFloat(goal, 0x18);
    if (Dot3(way, way) < near * near)
        return kActorGoalDone;
    auto* const drive = &ActorGoal_Param<MindDrive>(goal, 0x34);
    if (!GoalInt(goal, 0x1C))
        return entityMindHuman_Slot7_helper_82438038(mind, goal, &point, drive);
    return entityMindHuman_shared_82539D90(mind, &point, drive,
                                           mind->driveSpeed != 0.0f ? mind->driveSpeed : GoalFloat(goal, 0x20));
}

// 0x82438038
int32_t entityMindHuman_Slot7_helper_82438038(Entity_AC4* mind, ActorGoal* goal, const Vec4* point, MindDrive* drive)
{
    constexpr float kNearEnd = 0.9f;
    constexpr float kStuckTime = 3.0f;
    constexpr uint32_t kAnySet = 0xFFFFFFFFu;
    Entity* const entity = mind->entity;
    if (!entity->ride)
        return kActorGoalFailed;
    const auto drop = [mind] { Common_util_8227E2C0(mind, nullptr); };
    if (mind->path)
    {
        // The path fell short, so near its end it's time for the next.
        const WorldPathFollower* const block = mind->pathFollower;
        const NavigationHolder* const holder = entity->navigation ? entity->navigation->holder : nullptr;
        const float laps = static_cast<float>(std::max(block->path->lapCount, 1));
        const float progress = block->distance;
        const bool fellShort = holder && holder->walk && holder->walk->pathFallsShort;
        if (fellShort && progress / (block->path->length * laps) > kNearEnd)
        {
            drop();
        }
        else
        {
            float& last = ActorGoal_Param<float>(goal, 0xD4);
            float& stuck = ActorGoal_Param<float>(goal, 0xD8);
            if (progress <= last + 0.01f)
            {
                stuck += entity->frameTime;
                if (stuck > kStuckTime)
                {
                    drop();
                    stuck = 0.0f;
                }
            }
            else
            {
                stuck = 0.0f;
            }
            last = progress;
        }
    }
    if (mind->path)
    {
        const float limit = mind->driveSpeed != 0.0f ? mind->driveSpeed : GoalFloat(goal, 0x20);
        const Vec4 end = LoadVec(goal, 0xC0);
        return entityMindHuman_util_822384D8(mind, mind->path, mind->pathFollower, drive, limit, 0.0f, &end);
    }

    uint32_t& ownPath = ActorGoal_Param<uint32_t>(goal, 0x30);
    int32_t& foundEnd = ActorGoal_Param<int32_t>(goal, 0xD0);
    if (ownPath)
    {
        Common_util_822CFFC0(reinterpret_cast<WorldPath*>(Caff_Pointer(ownPath)));
        ownPath = 0;
        foundEnd = 0;
    }
    GameWorld* const world = entity->world;
    const NavigationSetup* const setup = world->navigation.setup;
    if (!setup)
        return kActorGoalFailed;
    const TargetBox* const target = entity->mind ? entity->mind->target : nullptr;
    Entity* const entities[3] = {entity, entity->ride, target ? target->entity : nullptr};
    const int32_t count = entities[2] ? 3 : 2;
    PathEngineContext* const context = MindNavigation_Context(setup, entity);
    Vec4 start;
    if (!entityMindHuman_util_823A6678(entity, entity->navigation, &entity->position, context, 5.0f, 10.0f, 250.0f, entities,
                                       count, kAnySet, 0, &start))
    {
        return kActorGoalFailed;
    }
    int32_t& hasOwnAgent = ActorGoal_Param<int32_t>(goal, 0xBC);
    if (!hasOwnAgent)
    {
        Entity_9B0* const navigation = NewNavigation(entity);
        Common_util_821B5998(world, navigation, 0, 0, setup->shapes[2], nullptr, start);
        if (entity->navigation)
            avatar_util_823975A8(entity->navigation);
        entity->navigation = navigation;
        navigation->hasNoAgent = 1;
        hasOwnAgent = 1;
    }
    Entity_9B0* const navigation = entity->navigation;
    if (!navigation || !navigation->holder || !navigation->holder->agent)
        return kActorGoalFailed;
    if (!foundEnd)
    {
        Vec4 end;
        if (!entityMindHuman_util_823A6678(entity, navigation, point, context, 5.0f, 5.0f, 0.0f, entities, count,
                                           kAnySet, 0, &end))
        {
            return kActorGoalFailed;
        }
        StoreVec(goal, 0xC0, end);
        foundEnd = 1;
    }
    const Vec4 end = LoadVec(goal, 0xC0);
    const int32_t result = entityMindHuman_Slot7_helper_823A6890(entity, navigation, &start, &end, context, entities,
                                                                 count, kAnySet);
    if (result != kActorGoalDone)
        return result;
    WorldPath* const path = entityMindHuman_Slot7_helper_824384A0(mind);
    if (!path)
        return kActorGoalFailed;
    Common_util_8227E2C0(mind, path);
    ownPath = Caff_Address(path);
    mind->pathFollower->hasStarted = 1;
    return kActorGoalRunning;
}

// 0x824384A0
WorldPath* entityMindHuman_Slot7_helper_824384A0(const Entity_AC4* mind)
{
    constexpr uint32_t kPoints = 8;
    const Entity* const entity = mind->entity;
    if (!entity->navigation)
        return nullptr;
    GameWorld* const world = entity->world;
    WorldPath* path = nullptr;
    InlineArray points;
    InlineArray_Init(&points, sizeof(MindPathPoint), kPoints, 0);
    if (entityMindHuman_Slot7_helper_823A6B70(entity, entity->navigation, &points))
    {
        path = entityMindHuman_util_822CFF10(world);
        path->isLoop = 0;
        entityMindHuman_Slot7_helper_825460D8(path, world, &points);
        entityMindHuman_util_822D0110(path);
        entityMindHuman_util_822D01F0(path);
    }
    InlineArray_Free(&points);
    return path;
}

// 0x821DA128
int32_t UsesStr_enterdriverseat(Entity_AC4* mind, ActorGoal* goal)
{
    if (!mind->path)
        return kActorGoalFailed;
    if (GoalInt(goal, 0x18))
        return UsesStr_enterdriverseat_helper(mind, goal);
    Entity* const entity = mind->entity;
    if (!entity->ride)
    {
        Entity* const vehicle = entity->wantedVehicle;
        if (!vehicle || Common_util_82200AA0(vehicle))
            return kActorGoalFailed;
        entity->targetVehicle = vehicle;
        return entityMindHuman_util_8227E5F8(mind, "enterdriverseat") ? kActorGoalRunning : kActorGoalFailed;
    }
    return entityMindHuman_util_822384D8(mind, mind->path, mind->pathFollower, &ActorGoal_Param<MindDrive>(goal, 0x30),
                                         GoalFloat(goal, 0x1C), GoalFloat(goal, 0x20), nullptr);
}

// 0x8243A2E8. The vehicle keeps to the velocity this gives, its angles a spline through the path's.
int32_t UsesStr_enterdriverseat_helper(Entity_AC4* mind, ActorGoal* goal)
{
    constexpr float kLeastAhead = 7.0f;
    constexpr float kAheadTime = 0.3f;
    constexpr float kAcceleration = 4.0f;
    constexpr float kPastEndTime = 0.1f; // three of the Xbox's updates, the furthest it got past the end
    constexpr uint32_t kReplayBits = 0x1E0000; // vehicleState's, which replay event 31 sets
    Entity* const vehicle = mind->entity->ride;
    if (!vehicle)
        return kActorGoalFailed;
    const WorldPathFollower* const block = mind->pathFollower;
    if (block->hasFinished)
    {
        if (vehicle->isBodyKeyframed)
        {
            // The end only counts once the player, seated behind the vehicle's middle, is through too. The Xbox's long
            // updates carried it that far.
            const auto* const last = InlineArray_End<WorldPathSegment*>(mind->path->segments)[-1];
            vehicle->keptVelocity = Scale(last->endPoint->direction, ActorGoal_Param<float>(goal, 0xB8));
            vehicle->keyframedTimeLeft = kPastEndTime;
        }
        vehicle->isBodyKeyframed = 0;
        return kActorGoalDone;
    }
    if (!vehicle->keyframedCount)
    {
        vehicle->isBodyKeyframed = 1;
        vehicle->keyframedCount = 1;
        vehicle->vehicleState &= ~kReplayBits;
    }

    WorldPathSegment* const segment = block->segment;
    const float t = block->segmentFraction;
    float limit = GoalFloat(goal, 0x1C);
    if (segment->endPoint->speedLimit != 0.0f)
        limit = segment->endPoint->speedLimit;
    const Vec4 from = AddScaled(segment->startPoint->position, segment->direction, segment->length * t);
    Vec4 ahead;
    SplinePath_GetPointAtDistance(segment, 0, &ahead, nullptr, std::max(kLeastAhead, limit * kAheadTime), 0.5f, from);
    float& speed = ActorGoal_Param<float>(goal, 0xB8);
    const float step = vehicle->frameTime * kAcceleration;
    speed += Clamp(limit * kToMetres - speed, -step, step);
    const Vec4 velocity = Scale(Vec3_Normalize(Sub(ahead, vehicle->position)), speed);
    float now[3];
    Common_util_82217FD0(vehicle, now);

    float a[3];
    PathAngles(segment->startPoint, segment->direction, a);
    float b[3];
    PathAngles(segment->endPoint, segment->next ? segment->next->direction : segment->direction, b);
    const WorldPathSegment* const next = segment->next ? segment->next : segment;
    float after[3];
    PathAngles(next->endPoint, next->next ? next->next->direction : next->direction, after);
    const WorldPathSegment* const previous = segment->previous ? segment->previous : segment;
    float before[3];
    PathAngles(previous->startPoint, previous->direction, before);
    EulerAngles_Wrap(a);
    EulerAngles_Wrap(b);
    EulerAngles_Wrap(after);
    EulerAngles_Wrap(before);
    EulerAngles_Wrap(now);
    const float wanted[3] = {SplineAngle(before[0], a[0], b[0], after[0], t),
                             SplineAngle(before[1], a[1], b[1], after[1], t), 0.0f};
    float turn[3];
    EulerAngles_Difference(turn, wanted, now);

    StoreVec(goal, 0xC0, velocity);
    std::copy(turn, turn + 3, &ActorGoal_Param<float>(goal, 0xD0));
    vehicle->keptVelocity = velocity;
    std::copy(turn, turn + 3, vehicle->keptTurnRates);
    return kActorGoalRunning;
}

// 0x82368B30
void EulerAngles_Wrap(float* angles)
{
    for (int32_t i = 0; i < 3; ++i)
        angles[i] = camera_modes::WrapTwoPi(angles[i]);
}

// 0x82246510
int32_t entityMindHuman_Slot7_helper_82246510(Entity_AC4* mind, ActorGoal* goal)
{
    Entity* const entity = mind->entity;
    Entity* const buggy = entity->buggy;
    if (!buggy)
        return kActorGoalFailed;
    float& time = ActorGoal_Param<float>(goal, 0x18);
    CountDown(&time, entity->frameTime);
    if (time <= 0.0f)
    {
        buggy->buggyParts.isReversing = 0;
        return kActorGoalDone;
    }
    buggy->buggyParts.isReversing = 1;

    const TargetBox* const target = mind->target;
    Vec4 way;
    if (target && GoalInt(goal, 0x1C))
    {
        way = Flat(Sub(target->shape.base, entity->position));
    }
    else
    {
        float angles[3];
        Common_util_82217FD0(entity, angles);
        way = Common_util_82208AE8(Vec4{}, angles[1], 1.0f);
    }
    PadSample& sample = WriteSample(entity->pad);
    sample.rightTrigger = 0.0f;
    sample.leftTrigger = 1.0f;
    const float far = GoalFloat(goal, 0x24);
    if (target && GoalInt(goal, 0x20) && DistanceSq(entity->position, target->shape.base) >= far * far)
        sample.leftTrigger = 0.0f;
    PushStick(entity->pad, Vec3_Normalize(way));
    return kActorGoalRunning;
}

// 0x8243B098
int32_t entityMindHuman_Slot7_helper_8243B098(Entity_AC4* mind, ActorGoal* goal)
{
    Entity* const entity = mind->entity;
    EntityAC8* const body = entity->body;
    Entity* const vehicle = entity->targetVehicle;
    if (Flag(body, kActorBodyFlagIsInVehicle))
    {
        if (entity->ride == vehicle)
            return kActorGoalDone;
        return CountDown(&ActorGoal_Param<float>(goal, 0x20), entity->frameTime) ? kActorGoalFailed : kActorGoalRunning;
    }
    if (!vehicle || !entityMindHuman_Slot7_helper_825FA288(vehicle, entity, GoalInt(goal, 0x1C), 1))
        return kActorGoalFailed;
    int32_t state;
    switch (Common_util_82617388(entity->boardingSeat))
    {
    case 2:
        state = 35; // actorBodyStateId_DriveVehicle
        break;
    case 4:
        state = 36; // actorBodyStateId_DriveVehicleGunner
        break;
    case 8:
        state = 38; // actorBodyStateId_DriveVehiclePassenger
        break;
    case 16:
        state = 37; // actorBodyStateId_DriveVehicleGunnerGrenade
        break;
    default:
        return kActorGoalFailed;
    }
    return Common_util_822495A8(body, state) ? kActorGoalRunning : kActorGoalFailed;
}

// 0x825FA288. The entity answers an offer by keeping the seat at boardingSeat.
int32_t entityMindHuman_Slot7_helper_825FA288(Entity* vehicle, Entity* entity, int32_t way, int32_t unk)
{
    constexpr uint32_t kHasPlaces = 0x8;
    int32_t any = 0;
    for (const Entity_1498* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if (entry->flags & kHasPlaces)
            any |= Common_util_8224C930(entry->block, vehicle, reinterpret_cast<Object*>(entity), way, 1, unk);
    }
    if (!any || entity->boardingVehicle != vehicle)
        return 0;
    const Entity_C40* const seat = entity->boardingSeat;
    if (!seat->firstPoint)
        return 0;
    switch (way)
    {
    case 1:
        return 1;
    case 2:
        return seat->isDriverSeat;
    case 4:
    case 16:
        return seat->flags & 1;
    case 8:
        return !seat->isDriverSeat && !(seat->flags & 1);
    default:
        return 0;
    }
}

// 0x8243B2C0. A gunner fires the weapon it sits at, a driver all the vehicle has.
int32_t entityMindHuman_Slot7_helper_8243B2C0(Entity_AC4* mind, ActorGoal* goal)
{
    Entity* const entity = mind->entity;
    Entity* const vehicle = entity->ride;
    Entity_C40* const seat = entity->seat;
    if (!vehicle || !seat)
        return kActorGoalFailed;
    float& wait = ActorGoal_Param<float>(goal, 0x28);
    CountDown(&wait, entity->frameTime);
    if (wait > 0.0f)
        return kActorGoalRunning;
    if (!seat->firstPoint)
        return kActorGoalFailed;
    if (seat->flags & 1)
    {
        BlockMessageBlockWeaponFire message{};
        message.type = kBlockMsgWeaponFire;
        message.block = seat;
        message.vehicle = seat->vehicle;
        message.skipsSelfHitTest = GoalInt(goal, 0x18);
        entity_strategy::Send(seat, &message);
        if (!message.hasFired)
            return kActorGoalRunning;
        wait = GoalFloat(goal, 0x20);
    }
    else if (seat->isDriverSeat)
    {
        BlockMessageWeaponFire message{};
        message.type = kVehicleMsgWeaponFire;
        message.shooter = entity;
        message.ignoresOwnVehicle = GoalInt(goal, 0x18);
        actor_state::Send(vehicle, &message);
        if (!message.hasFired)
            return kActorGoalRunning;
    }
    else
    {
        return kActorGoalFailed;
    }
    int32_t& shots = ActorGoal_Param<int32_t>(goal, 0x24);
    return ++shots == GoalInt(goal, 0x1C) ? kActorGoalDone : kActorGoalRunning;
}

// 0x82437230. Done no sooner than its least time, failed after its most.
int32_t entityMindHuman_Slot7_helper_82437230(Entity_AC4* mind, ActorGoal* goal)
{
    const Entity* const entity = mind->entity;
    float& least = ActorGoal_Param<float>(goal, 0x24);
    float& most = ActorGoal_Param<float>(goal, 0x20);
    CountDown(&least, entity->frameTime);
    if (!mind->target || !Flag(entity->body, kActorBodyFlagIsGunner) || !entity->seat)
        return kActorGoalFailed;
    if (entityMindHuman_Slot7_helper_8254FCE0(entity->seat, mind->target) && least <= 0.0f)
        return kActorGoalDone;
    if (most == 0.0f || CountDown(&most, entity->frameTime))
        return kActorGoalFailed;
    return kActorGoalRunning;
}

// 0x8254FCE0
bool entityMindHuman_Slot7_helper_8254FCE0(VehicleBlock* seat, const TargetBox* box)
{
    // The step toward the angle, whether that's all of it in reached.
    const auto stepBy = [](float angle, float most, bool* reached) {
        *reached = std::fabs(angle) <= std::fabs(most);
        return *reached ? angle : angle / std::fabs(angle) * most;
    };
    const Entity* const vehicle = seat->vehicle;
    const float dt = vehicle->frameTime;
    const Vec4 origin = seat->transform.r[3];
    const Vec4 up = Quat_Rotate(vehicle->rotation, kUp);
    Vec4 muzzle{};
    Vec4 direction{};
    Vec4 rotation;
    entityMindHuman_util_8225E700(seat, &muzzle, &direction, &rotation, nullptr);
    Vec4 aim;
    entityMindHuman_Slot7_helper_82550260(box, seat, &aim);
    aim.y += box->shape.axis.y * 0.5f;

    const Vec4 facing = Vec3_Normalize(Flat(direction));
    const Vec4 to = Vec3_Normalize(Sub(Flat(aim), Flat(origin)));
    float yaw = Math_Acos(Dot3(facing, to));
    if (Dot3(Vec3_Cross(to, up), facing) > 0.0f)
        yaw = -yaw;
    bool yawReached;
    yaw = stepBy(yaw, seat->yawSpeed * dt, &yawReached);
    if (!std::isfinite(yaw))
        yaw = 0.0f;
    seat->aimYaw -= yaw;

    const Vec4 toAim = Vec3_Normalize(Sub(aim, seat->aimOrigin));
    const Vec4 level = Vec3_Normalize(Vec3_Cross(Vec3_Cross(up, toAim), up));
    const float pitch = entityMindHuman_Slot7_helper_82550380(&aim, &muzzle, &level, &up, seat);
    bool pitchReached;
    const float step = stepBy(pitch - seat->aimPitch, seat->pitchSpeed * dt, &pitchReached);
    seat->aimPitch = Clamp(seat->aimPitch + step, seat->minPitchDegrees * entity_mind::kDegrees, seat->maxPitchDegrees * entity_mind::kDegrees);
    return pitchReached && yawReached;
}

// 0x82550260
void entityMindHuman_Slot7_helper_82550260(const TargetBox* box, const VehicleBlock* seat, Vec4* out)
{
    constexpr float kStillSq = 0.01f;
    const Vec4& position = box->shape.base;
    const AvatarProjectile* const projectile = NextProjectile(seat);
    const float time =
        projectile ? entity_strategy::Distance(position, seat->transform.r[3]) / projectile->flightSpeed : 0.0f;
    const Vec4 way = Flat(box->velocity);
    if (time <= 0.0f || Dot3(way, way) <= kStillSq)
        *out = position;
    else
        *out = AddScaled(position, Vec3_Normalize(way), time);
}

// 0x82550380. The lower of the two arcs for a projectile that falls, its pitch now when that can't reach it.
float entityMindHuman_Slot7_helper_82550380(const Vec4* aim, const Vec4* muzzle, const Vec4* axis, const Vec4* up,
                                            VehicleBlock* seat)
{
    constexpr uint32_t kFalls = 0x8;
    const AvatarProjectile* const projectile = NextProjectile(seat);
    if (projectile && (projectile->bodyFlags & kFalls))
    {
        const Vec4 way = Sub(*aim, *muzzle);
        const float speedSq = projectile->flightSpeed * projectile->flightSpeed;
        const float gravity = actor_state::Length3(seat->vehicle->world->gravity);
        const float reach = speedSq / (gravity == 0.0f ? 1.0f : gravity);
        if (Dot3(way, way) > reach * reach)
            return seat->aimPitch;
        const float across = actor_state::LengthXZ(way);
        const float root =
            speedSq * speedSq - (gravity * (across * across) + way.y * speedSq * 2.0f) * gravity;
        if (root <= 0.0f)
            return seat->aimPitch;
        const float pitch = -Math_AtanFast((speedSq - std::sqrt(root)) / (across * gravity));
        Vec4 position;
        Vec4 direction;
        Vec4 rotation;
        entityMindHuman_util_8225E700(seat, &position, &direction, &rotation, nullptr); // it may move on its firePoint
        return pitch;
    }
    const Vec4 to = Vec3_Normalize(Sub(*aim, seat->aimOrigin));
    const float pitch = Math_Acos(Dot3(*axis, to));
    return Dot3(to, *up) > 0.0f ? -pitch : pitch;
}
