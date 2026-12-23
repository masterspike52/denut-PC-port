#include "game/entity_mind_drive.h"

#include <algorithm>
#include <cmath>

#include "game/actor_drone.h"
#include "game/camera_modes.h"
#include "game/entity_math.h"
#include "game/entity_strategy.h"
#include "game/level_shapes.h"
#include "game/scene_control_common.h"
#include "game/script_conditions.h"
#include "game/state_common.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_jet.h"
#include "game/vehicle_boat.h"
#include "game/vehicle_flight.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"

using camera_modes::WrapPi;
using camera_modes::WrapTwoPi;
using entity_strategy::AddScaled;
using entity_strategy::Distance;
using entity_strategy::DistanceXZ;
using entity_strategy::Dot3;
using entity_strategy::Sub;

namespace
{
constexpr Vec4 kUp{0.0f, 1.0f, 0.0f, 0.0f};
constexpr float kMilesPerHour = 2.2369974f;
constexpr float kFastEnough = 12.0f; // from here on what it goes toward counts, not what it faces
constexpr float kHalfPi = 1.5707964f;
constexpr float kQuarterPi = 0.7853982f;
constexpr uint32_t kFlippedFlags = 8 | 0x20; // Entity::vehicleState's

PadSample& WriteSample(WorldPad* pad)
{
    return pad->state.samples[pad->state.latestIndex];
}

void Brake(WorldPad* pad)
{
    PadSample& sample = WriteSample(pad);
    sample.leftX = 0.0f;
    sample.leftY = 0.0f;
    sample.rightTrigger = 0.0f;
    sample.leftTrigger = 1.0f;
}

float Clamp1(float value)
{
    return std::clamp(value, -1.0f, 1.0f);
}

bool SignDiffers(float a, float b)
{
    return (a >= 0.0f) != (b >= 0.0f);
}

// The share of its speed in miles an hour a buggy looks ahead by.
float BuggyLook(const Entity* buggy)
{
    switch (buggy->buggyKind)
    {
    case 0:
    case 2:
    case 3:
        return 0.5f;
    case 1:
        return 0.27f;
    default:
        return 0.0f;
    }
}

int32_t FlightMode(const Entity* vehicle)
{
    const auto* const flight = static_cast<const VehicleFlight1064*>(vehicle->controllers[1]);
    return flight ? flight->flightKind : 0;
}

float VehicleLook(const Entity* vehicle, int32_t kind)
{
    if (vehicle->specospyAction)
        return 0.4f;
    switch (kind)
    {
    case 0:
        return 0.2f;
    case 1:
        return FlightMode(vehicle) == 1 ? 0.5f : 0.7f;
    case 2:
        return 0.4f;
    default:
        return 0.0f;
    }
}

// Whether a buggy or walker is still braking to get unstuck.
bool StillBraking(const Entity* entity, MindDrive* drive, WorldPad* pad)
{
    if (!drive->isBraking)
        return false;
    drive->stuckTime += entity->frameTime;
    if (drive->stuckTime < 2.0f)
    {
        Brake(pad);
        return true;
    }
    drive->stuckTime = 0.0f;
    drive->isBraking = 0;
    return false;
}

// The part of the steer what's driven gives: where it is and how it moves.
void StartSteer(MindSteer* steer, const Entity* driven, const Entity* entity)
{
    steer->timeStep = scene_control::WorldStep(entity->world);
    steer->position = driven->position;
    steer->stepMove = AddScaled(Vec4{}, driven->velocity, steer->timeStep);
    steer->speed = actor_state::Length3(driven->velocity) * kMilesPerHour;
}

void SteerAngles(MindSteer* steer, Entity* driven)
{
    float angles[3];
    Common_util_82217FD0(driven, angles);
    steer->facingYaw = angles[1];
    Vector3_ToYaw(&steer->movingYaw, steer->stepMove);
    Vector3_ToYaw(&steer->aimYaw, steer->toAimPoint);
    Vector3_PitchAngle(&steer->aimPitch, steer->toAimPoint);
}

float MovingYaw(const MindSteer* steer)
{
    return steer->speed > kFastEnough ? steer->movingYaw : steer->facingYaw;
}

// How far off the yaw it has to have ahead it is.
float TurnAhead(const MindSteer* steer)
{
    return std::fabs(WrapPi(MovingYaw(steer) - steer->nextYaw));
}

float TurnSpeed(const MindSteer* steer, float turn, float grip)
{
    return std::sqrt(steer->turnDistance / turn * steer->gravity * grip) * kMilesPerHour;
}

// The controller of a throttle that goes for a speed: the sum starts over from what it was as the error turns.
float SpeedControl(MindDrive* drive, const MindSteer* steer, float error, float restart, float sumGain, float rateGain,
                   float gain)
{
    if (drive->speedErrorSum != 0.0f && SignDiffers(drive->speedError, error))
        drive->speedErrorSum = (drive->throttle - drive->throttleGainPart - drive->throttleRatePart) * restart;
    const float rate = (error - drive->speedError) / steer->timeStep * rateGain;
    const float value = Clamp1(drive->speedErrorSum * sumGain + rate + error * gain);
    drive->speedError = error;
    drive->speedErrorSum += steer->timeStep * error;
    drive->throttleGainPart = error * gain;
    drive->throttleRatePart = rate;
    drive->throttle = value;
    return value;
}

void PutThrottle(float value, float* throttle, float* brake)
{
    if (value < 0.0f)
    {
        *throttle = 0.0f;
        *brake = std::fabs(value);
    }
    else
    {
        *throttle = value;
    }
}

// The wanted speed under the path's, scaled.
float ScaledSpeed(const MindSteer* steer, float speed, float limit)
{
    const float scaled = std::min(steer->speedScale * limit, speed);
    return steer->pathSpeedLimit != 0.0f && scaled > steer->pathSpeedLimit ? steer->pathSpeedLimit : scaled;
}

Vec4 Lerp(const Vec4& a, const Vec4& b, float t)
{
    return AddScaled(a, Sub(b, a), t);
}

// The point across the path where the segment ends.
Vec4 AcrossEnd(const WorldPathSegment* segment, float blend)
{
    return Lerp(segment->endPoint->innerPoint, segment->endPoint->outerPoint, blend);
}

Vec4 Flat(const Vec4& v)
{
    return Vec4{v.x, 0.0f, v.z, 0.0f};
}

float VehicleRadius(const Entity* vehicle)
{
    return vehicle->modelScale * vehicle->capsuleRadius * vehicle->scaleZ;
}

float VehicleWidth(const Entity* vehicle)
{
    return vehicle->modelScale * vehicle->scaleZ * (vehicle->localBoxMax.x - vehicle->localBoxMin.x);
}

// Points the steer at the point, to go on from there the way next goes.
void SteerAround(MindSteer* steer, const Vec4& point, const Vec4& toPoint, const Vec4& next, const Vec4& from)
{
    float yaw = 0.0f;
    float nextYaw = 0.0f;
    Vector3_ToYaw(&yaw, toPoint);
    Vector3_ToYaw(&nextYaw, next);
    steer->aimPoint = point;
    steer->toAimPoint = toPoint;
    steer->turnDistance = std::max(20.0f, Distance(from, point));
    steer->nextYaw = WrapTwoPi(WrapPi(nextYaw - yaw) * 0.5f + yaw);
}

// Where the other's place across the path is, brought onto the line the block steers along.
Vec4 PassLine(const WorldPathFollower* block, const WorldPathFollower* other, const Vec4& position)
{
    const WorldPathSegment* const segment = other->segment;
    const Vec4 near20 = Lerp(segment->startPoint->innerPoint, segment->endPoint->innerPoint, other->segmentFraction);
    const Vec4 near30 = Lerp(segment->startPoint->outerPoint, segment->endPoint->outerPoint, other->segmentFraction);
    const WorldPathSegment* const ahead = block->aimSegment;
    const Vec4 far20 = Lerp(ahead->startPoint->innerPoint, ahead->endPoint->innerPoint, block->aimFraction);
    const Vec4 far30 = Lerp(ahead->startPoint->outerPoint, ahead->endPoint->outerPoint, block->aimFraction);
    return Lerp(far20, far30, DistanceXZ(near20, position) / Distance(near20, near30));
}

float LapProgress(const WorldPathFollower* block)
{
    const float length = block->path->length;
    const float laps = block->distance / length;
    return static_cast<float>(
        (laps - static_cast<float>(std::nearbyint(static_cast<double>(laps) - 0.49999999))) * length);
}
} // namespace

// 0x822011B0
void entityMindHuman_shared_822011B0(Entity_AC4* mind, MindDrive* drive)
{
    Entity* const entity = mind->entity;
    if (actor_state::IsLocal(entity) && Common_util_822012A8(entity) &&
        actor_state::Length3(Common_util_8227C4F0(&entity->body->velocityHistory, 20)) < 1.0f)
    {
        drive->stuckTime += entity->frameTime;
        if (drive->stuckTime < 10.0f)
            return;
        drive->isBraking = 1;
    }
    drive->stuckTime = 0.0f;
}

// 0x82203850
int32_t entityMindHuman_shared(Entity_AC4* mind, WorldPathFollower* block, MindDrive* drive, float limit)
{
    Entity* const entity = mind->entity;
    Entity* const buggy = entity->buggy;
    if (!actor_state::Flag(entity->body, kActorBodyFlagIsInBuggy) || !buggy)
        return kActorGoalFailed;
    if (StillBraking(entity, drive, entity->pad))
        return kActorGoalRunning;
    entityMindHuman_shared_822011B0(mind, drive);

    MindSteer steer;
    steer.buggy = buggy;
    StartSteer(&steer, buggy, entity);
    if (block->hasFinished)
        return kActorGoalDone;
    block->aimDistance = BuggyLook(buggy) * steer.speed;
    steer.aimPoint = block->aimPoint;
    steer.toAimPoint = Sub(block->aimPoint, entity->position);
    steer.isOnPath = block->isOnPath;
    SteerAngles(&steer, buggy);
    steer.yawError = WrapPi(MovingYaw(&steer) - steer.aimYaw);
    if (steer.isOnPath)
        steer.nextYaw = entityMindHuman_util_82259960(block, steer.movingYaw, std::max(steer.speed * 0.7f, 2.0f), 10.0f,
                                                    &steer.turnDistance);
    else
        steer.nextYaw = steer.aimYaw;
    steer.wantedHeight = block->aimHeight;
    entityMindHuman_shared_825398F8(drive, &steer, entity->pad, limit);
    return kActorGoalRunning;
}

// 0x82539340
int32_t entityMindHuman_shared_82539340(Entity_AC4* mind, const Vec4* point, MindDrive* drive, float limit,
                                        int32_t unstick)
{
    Entity* const entity = mind->entity;
    Entity* const buggy = entity->buggy;
    if (!actor_state::Flag(entity->body, kActorBodyFlagIsInBuggy) || !buggy)
        return kActorGoalFailed;
    if (unstick)
    {
        if (StillBraking(entity, drive, entity->pad))
            return kActorGoalRunning;
        entityMindHuman_shared_822011B0(mind, drive);
    }

    MindSteer steer;
    steer.buggy = buggy;
    StartSteer(&steer, buggy, entity);
    const Vec4 toPoint = Sub(*point, entity->position);
    steer.toAimPoint = AddScaled(Vec4{}, toPoint, BuggyLook(buggy) * steer.speed / actor_state::Length3(toPoint));
    steer.aimPoint = AddScaled(steer.position, steer.toAimPoint, 1.0f);
    SteerAngles(&steer, buggy);
    steer.nextYaw = steer.aimYaw;
    steer.yawError = WrapPi(steer.facingYaw - steer.aimYaw);
    entityMindHuman_shared_825398F8(drive, &steer, entity->pad, limit);
    return kActorGoalRunning;
}

// 0x82539640
int32_t entityMindHuman_Slot7_helper_82539640(Entity_AC4* mind, const Vec4* point, MindDrive* drive, float limit)
{
    Entity* const entity = mind->entity;
    if (StillBraking(entity, drive, entity->pad))
        return kActorGoalRunning;
    entityMindHuman_shared_822011B0(mind, drive);

    MindSteer steer;
    StartSteer(&steer, entity, entity);
    const Vec4 toPoint = Sub(*point, entity->position);
    steer.toAimPoint = AddScaled(Vec4{}, toPoint, steer.speed * 0.2f / actor_state::Length3(toPoint));
    steer.aimPoint = AddScaled(steer.position, steer.toAimPoint, 1.0f);
    SteerAngles(&steer, entity);
    steer.nextYaw = steer.aimYaw;
    steer.yawError = WrapPi(MovingYaw(&steer) - steer.aimYaw);
    entityMindHuman_shared_825398F8(drive, &steer, entity->pad, limit);
    return kActorGoalRunning;
}

// 0x821DF078
int32_t Common_util_821DF078(const Entity* vehicle)
{
    int32_t kind = 0;
    float most = 0.0f;
    for (int32_t i = 0; vehicle && i < 4; ++i)
    {
        const Entity_1060* const part = vehicle->controllers[i];
        if (part && part->activity > most)
        {
            kind = i;
            most = part->activity;
        }
    }
    return kind;
}

// 0x82539D90
int32_t entityMindHuman_shared_82539D90(Entity_AC4* mind, const Vec4* point, MindDrive* drive, float limit)
{
    Entity* const entity = mind->entity;
    Entity* const vehicle = entity->ride;
    if (!actor_state::Flag(entity->body, kActorBodyFlagIsDriver) || !vehicle)
        return kActorGoalFailed;

    MindSteer steer;
    steer.vehicle = vehicle;
    steer.vehicleKind = Common_util_821DF078(vehicle);
    entityMindHuman_util_82238C58(mind, nullptr, drive, &steer, limit, 0.0f);
    steer.gravity = actor_state::Length3(entity->world->gravity);
    StartSteer(&steer, vehicle, entity);
    const Vec4 toPoint = Sub(*point, vehicle->position);
    steer.turnDistance = actor_state::Length3(toPoint);
    steer.toAimPoint = AddScaled(Vec4{}, toPoint,
                            std::max(VehicleLook(vehicle, steer.vehicleKind) * steer.speed / steer.turnDistance, 2.5f));
    steer.aimPoint = AddScaled(steer.position, steer.toAimPoint, 1.0f);
    SteerAngles(&steer, vehicle);
    drive->facingYawError = WrapPi(steer.facingYaw - steer.aimYaw);
    if (!drive->isReversing && steer.vehicleKind != 2)
        drive->isReversing = entityMindHuman_util(&steer, point);
    steer.wantedHeight = point->y;
    steer.yawError = steer.speed > kFastEnough ? WrapPi(steer.movingYaw - steer.aimYaw) : drive->facingYawError;
    if (std::fabs(WrapPi(steer.facingYaw - steer.movingYaw)) > kHalfPi)
        steer.speed = -steer.speed;
    steer.nextYaw = steer.aimYaw;
    steer.pathSpeedLimit = 0.0f;
    steer.speedScale = 1.0f;
    entityMindHuman_util_8253A160(drive, &steer, entity->pad, limit);
    return kActorGoalRunning;
}

// 0x822384D8
int32_t entityMindHuman_util_822384D8(Entity_AC4* mind, WorldPath* path, WorldPathFollower* block,
                                      MindDrive* drive, float limit, float offPath, const Vec4* dest)
{
    Entity* const entity = mind->entity;
    Entity* const vehicle = entity->ride;
    if (!actor_state::Flag(entity->body, kActorBodyFlagIsDriver) || !vehicle)
        return kActorGoalFailed;

    MindSteer steer;
    steer.vehicle = vehicle;
    steer.vehicleKind = vehicle->specospyAction ? 1 : Common_util_821DF078(vehicle);
    steer.gravity = actor_state::Length3(entity->world->gravity);
    StartSteer(&steer, vehicle, entity);
    if (block->hasFinished)
        return kActorGoalDone;
    entityMindHuman_util_82238C58(mind, block, drive, &steer, limit, offPath);

    drive->jumpDelay -= vehicle->frameTime;
    if (drive->jumpDelay <= 0.0f)
    {
        drive->jumpDelay += 1.0f;
        const uint32_t type = block->segment->endPoint->type;
        if ((steer.vehicleKind == 0 && type == 2) || (steer.vehicleKind == 1 && FlightMode(vehicle) == 1 && type == 0))
            entityStrategyNineBall_util_825D8BF0(vehicle, 9);
    }
    if (drive->vehicleKind != steer.vehicleKind)
    {
        drive->throttle = 0.0f;
        drive->previousWantedHeight = 0.0f;
        drive->heightError = 0.0f;
        drive->heightErrorSum = 0.0f;
        drive->unk3C = 0;
        drive->unk40 = 0;
        drive->throttleGainPart = 0.0f;
        drive->throttleRatePart = 0.0f;
    }
    drive->vehicleKind = steer.vehicleKind;

    steer.aimPoint = block->aimPoint;
    steer.toAimPoint = Sub(block->aimPoint, steer.position);
    steer.isOnPath = block->isOnPath;
    block->aimDistance = std::max(VehicleLook(vehicle, steer.vehicleKind) * steer.speed, 15.0f);
    float speed = 0.0f;
    int32_t around = entityMindHuman_util_helper_82538308(path, block, drive, &steer, limit, &speed);
    if (!around && steer.vehicleKind == 0)
    {
        const float look = std::max(steer.speed * 0.7f, 75.0f);
        SplinePath_GetPointAtDistance(block->segment, 1, &steer.pathPoint, nullptr, look, block->pathBlend, steer.position);
        around = entityMindHuman_util_helper_8224D778(mind, path, block, drive, &steer, look);
    }

    SteerAngles(&steer, vehicle);
    if (std::fabs(WrapPi(steer.facingYaw - steer.movingYaw)) > kHalfPi)
        steer.speed = -steer.speed;
    float distance = 15.0f;
    const float yaw = steer.isOnPath ? entityMindHuman_util_82259960(block, steer.movingYaw, 50.0f, 20.0f, &distance)
                                  : steer.aimYaw;
    if (!around || distance / std::fabs(WrapPi(yaw - steer.movingYaw)) <
                       steer.turnDistance / std::fabs(WrapPi(steer.nextYaw - steer.movingYaw)))
    {
        steer.turnDistance = distance;
        steer.nextYaw = yaw;
    }
    if (!around)
    {
        Vec4 straight;
        entityMindHuman_util_helper(block, &straight, steer.position);
        if (Distance(steer.position, straight) > Distance(steer.position, steer.aimPoint))
        {
            const float facing = MovingYaw(&steer);
            float straightYaw = 0.0f;
            Vector3_ToYaw(&straightYaw, Sub(straight, steer.position));
            if (std::fabs(WrapPi(facing - straightYaw)) + 0.08726646f < std::fabs(WrapPi(facing - steer.aimYaw)))
                steer.aimYaw = straightYaw;
        }
    }

    drive->facingYawError = WrapPi(steer.facingYaw - steer.aimYaw);
    steer.yawError = steer.speed > kFastEnough ? WrapPi(steer.movingYaw - steer.aimYaw) : drive->facingYawError;
    if (!drive->isReversing && steer.vehicleKind == 0)
        drive->isReversing = entityMindHuman_util(&steer, dest);
    steer.wantedHeight = block->aimHeight;
    steer.pathSpeedLimit = block->segment->endPoint->speedLimit;
    if (speed != 0.0f)
        steer.pathSpeedLimit = steer.pathSpeedLimit <= 0.0f ? speed : std::min(steer.pathSpeedLimit, speed);
    steer.speedScale = 1.0f - (block->levelPathBlend - 0.5f) * 0.5f;
    if (limit != 0.0f)
    {
        if (block->overtaking)
            steer.speedScale += 10.0f / limit;
        else if (block->overtakenBy)
            steer.speedScale -= 10.0f / limit;
    }
    entityMindHuman_util_8253A160(drive, &steer, entity->pad, limit);
    return kActorGoalRunning;
}

// 0x821C2568
int32_t entityMindHuman_util(const MindSteer* steer, const Vec4* dest)
{
    const Entity* const driven = steer->vehicle ? steer->vehicle : steer->buggy;
    const float turn = std::fabs(WrapPi(steer->facingYaw - steer->aimYaw));
    if (turn > 2.0943952f)
        return 1;
    return dest &&
           Distance(*dest, driven->position) < driven->modelScale * driven->scaleZ * (driven->localBoxMax.z - driven->localBoxMin.z) &&
           turn > kQuarterPi;
}

// 0x82238C58
void entityMindHuman_util_82238C58(Entity_AC4* mind, WorldPathFollower* block, MindDrive* drive, const MindSteer* steer,
                                   float limit, float offPath)
{
    Entity* const entity = mind->entity;
    EntityAC8* const body = entity->body;
    if (!actor_state::IsLocal(entity) || !Common_util_822012A8(entity))
        return;
    if (drive->isReversing)
    {
        drive->reverseTime += entity->frameTime;
        if (drive->reverseTime > 1.0f && std::fabs(drive->facingYawError) < 0.43633232f)
        {
            drive->stuckTime = 0.0f;
            drive->isReversing = 0;
            drive->reverseTime = 0.0f;
        }
    }
    if (limit == 0.0f || (limit - 10.0f) * 0.4470278f > 1.0f)
    {
        if (actor_state::Length3(Common_util_8227C4F0(&body->velocityHistory, 20)) >= 1.0f)
        {
            drive->stuckTime = 0.0f;
        }
        else
        {
            drive->stuckTime += entity->frameTime;
            if (drive->stuckTime >= 2.0f)
            {
                drive->reverseTime = 0.0f;
                drive->isReversing = !drive->isReversing;
                drive->stuckTime = 0.0f;
            }
        }
    }

    const uint32_t flags = steer->vehicle->vehicleState;
    const bool flipped = (flags & 1) && (flags & kFlippedFlags);
    bool reorient = drive->wheelsOffTime >= 8.0f;
    if (!reorient && flipped)
    {
        drive->flippedTime += entity->frameTime;
        reorient = drive->flippedTime >= 2.0f;
    }
    if (reorient)
    {
        if (Object* const state = body->stateObject)
        {
            WorldMessage message{kMsgBanjoActorReorientDrivenVehicle};
            state->objectClass->handleMessage(state, &message);
        }
        drive->wheelsOffTime = 0.0f;
    }
    if (reorient || !flipped)
        drive->flippedTime = 0.0f;

    if (offPath == 0.0f || !block->hasStarted)
        return;
    if (!block->isOnPath)
    {
        drive->offPathTime += entity->frameTime;
        if (drive->offPathTime < offPath)
            return;
        entity->isDriveOffPath = 1;
        drive->stuckTime = 0.0f;
        drive->flippedTime = 0.0f;
        drive->isReversing = 0;
    }
    drive->offPathTime = 0.0f;
}

// 0x82259960
float entityMindHuman_util_82259960(const WorldPathFollower* block, float yaw, float look, float least, float* out)
{
    // The yaw the segment blends to its next one's at the part of its length.
    const auto blended = [](const WorldPathSegment* segment, float part) {
        const WorldPathSegment* const next = segment->next ? segment->next : segment;
        return WrapPi(WrapTwoPi(WrapPi(next->yaw - segment->yaw) * part + segment->yaw));
    };
    const WorldPathSegment* segment = block->segment;
    const float at = block->segmentFraction * segment->length;
    float rest = segment->length - at;
    if (rest > look)
    {
        *out = look;
        return blended(segment, (at + look) / segment->length);
    }
    if (segment->next)
        segment = segment->next;
    float best = segment->yaw;
    float ratio = rest / std::fabs(WrapPi(best - yaw));
    *out = rest;
    while (rest < look)
    {
        rest += segment->length;
        if (rest > look)
        {
            const float angle = blended(segment, (segment->length - (rest - look)) / segment->length);
            if (!(look / std::fabs(WrapPi(angle - yaw)) < ratio) && *out >= least)
                return best;
            *out = look;
            return angle;
        }
        if (segment->next)
            segment = segment->next;
        const float turn = look / std::fabs(WrapPi(segment->yaw - yaw));
        if (turn < ratio || *out < least)
        {
            ratio = turn;
            best = segment->yaw;
            *out = rest;
        }
    }
    return best;
}

// 0x821E3D60
void entityMindHuman_util_helper(const WorldPathFollower* block, Vec4* out, const Vec4& position)
{
    WorldPathSegment* hit = nullptr;
    for (const float distance : {100.0f, 50.0f, 25.0f})
    {
        Vec4 point;
        WorldPathSegment* segment = nullptr;
        SplinePath_GetPointAtDistance(block->segment, 1, &point, &segment, distance, block->pathBlend, position);
        if (entityMindHuman_shared_821E0498(block->segment, segment, &hit, position, point))
        {
            *out = point;
            return;
        }
    }
    *out = AcrossEnd(hit, block->pathBlend);
}

// 0x821E0498
int32_t entityMindHuman_shared_821E0498(WorldPathSegment* first, const WorldPathSegment* last, WorldPathSegment** hit,
                                        const Vec4& from, const Vec4& to)
{
    const Vec4 delta = Sub(to, from);
    for (WorldPathSegment* segment = first; segment; segment = segment->next)
    {
        float t = 0.0f;
        const Vec4 normal = segment->endPoint->reverseDirection;
        Plane_IntersectSegment(&normal, -segment->endPoint->planeDistance, &from, &delta, &t);
        const Vec4 point = t > 0.0f ? AddScaled(from, delta, t) : to;
        if (Dot3(segment->sideNormal, point) - segment->sideDistance < 4.0f || Dot3(segment->otherSideNormal, point) - segment->otherSideDistance < 4.0f)
        {
            *hit = segment;
            return 0;
        }
        if (segment == last)
            break;
    }
    return 1;
}

// 0x82538308
int32_t entityMindHuman_util_helper_82538308(WorldPath* path, WorldPathFollower* block, MindDrive* drive,
                                             MindSteer* steer, float limit, float* speed)
{
    const Entity* const vehicle = steer->vehicle;
    WorldPathFollower* other = block->overtakenBy ? block->overtakenBy : block->overtaking;
    if (other)
    {
        drive->wantsOvertakeTime = 0.0f;
    }
    else
    {
        other = entityMindHuman_util_helper_822D04D8(path, block);
        if (block->passSide)
        {
            drive->overtakeDelay = 5.0f;
            block->overtaking = nullptr;
            block->passSide = 0;
        }
        drive->overtakingTime = 0.0f;
        if (other && other->overtaking && other->overtaking != block)
            other = other->overtaking;
    }
    *speed = 0.0f;
    drive->overtakeDelay = std::max(drive->overtakeDelay - vehicle->frameTime, 0.0f);
    if (!other)
        return 0;
    const Entity* const ridden = Common_util_822179F0(other->entity);
    if (!ridden)
        return 0;

    const float otherSpeed = actor_state::Length3(ridden->velocity) * kMilesPerHour;
    float top = std::max(vehicle->driveSummary.topSpeed, vehicle->driveSummary.wingTopSpeed);
    if (limit != 0.0f)
        top = std::min(limit, top);
    top = std::min(top, drive->turnSpeedLimit);
    const float lead = top - otherSpeed;
    const Vec4 otherAt = entity_strategy::TransformPoint(ridden->capsuleBase, ridden->transform);
    const Vec4 at = entity_strategy::TransformPoint(vehicle->capsuleBase, vehicle->transform);
    const float otherRadius = VehicleRadius(ridden);
    const float room = VehicleWidth(vehicle) + otherRadius;
    const float gap = Distance(otherAt, at) - otherRadius - VehicleRadius(vehicle);
    // Heads for the point beside the line, unless what it heads for now is better.
    const auto passBeside = [&](const Vec4& line, const Vec4& point) {
        const Vec4 toPoint = Sub(point, steer->position);
        if (!entityMindHuman_shared_82539100(steer, other->segment, toPoint, at, line, point))
            return 0;
        SteerAround(steer, point, toPoint, Sub(steer->aimPoint, point), at);
        return 1;
    };

    if (block->overtakenBy)
    {
        drive->overtakingTime += ridden->frameTime;
        const Vec4 line = PassLine(block, other, ridden->position);
        const float share = std::min(drive->overtakingTime * 0.5f, 1.0f) * (block->passSide != 1 ? -1.0f : 1.0f);
        Vec4 point = AddScaled(line, other->segment->startPoint->sideDirection, share * room);
        entityMindHuman_util_helper_822D0D08(block->aimSegment, &point);
        return passBeside(line, point);
    }

    if (!block->overtaking)
    {
        if (gap >= 15.0f)
            return 0;
        const bool quick = lead > 40.0f;
        if ((quick && block->hasStarted) || (drive->overtakeDelay == 0.0f && !other->overtaking && !other->overtakenBy && lead > 15.0f))
        {
            drive->wantsOvertakeTime += ridden->frameTime;
            if (drive->wantsOvertakeTime > 0.15f || quick || Common_util_82206CB0(other->entity))
            {
                bool negative;
                if (Common_util_82206CB0(other->entity))
                {
                    const WorldPathSegment* const segment = other->segment;
                    negative = Dot3(segment->sideNormal, otherAt) - segment->sideDistance >=
                               Dot3(segment->otherSideNormal, otherAt) - segment->otherSideDistance;
                }
                else
                {
                    const WorldPathPoint* const start = block->segment->startPoint;
                    negative = Dot3(start->sideDirection, Vec3_Normalize(Sub(start->innerPoint, start->position))) <= 0.0f;
                }
                block->passSide = negative ? -1 : 1;
                block->overtaking = other;
                other->overtakenBy = block;
                other->passSide = negative ? 1 : -1;
                drive->wantsOvertakeTime = 0.0f;
            }
        }
        *speed = std::max(10.0f, Math_Remap(gap, 5.0f, 15.0f, otherSpeed - 10.0f, otherSpeed));
        return 0;
    }

    const float mine = LapProgress(block);
    float theirs = LapProgress(other);
    const float length = other->path->length;
    const float wrapped = mine - theirs >= 0.0f ? theirs + length : theirs - length;
    if (std::fabs(mine - theirs) > std::fabs(mine - wrapped))
        theirs = wrapped;
    const float ahead = theirs - mine;
    drive->overtakingTime += ridden->frameTime;
    const bool passed = drive->overtakingTime > 0.5f && ((block->rank < other->rank && ahead < -10.0f) ||
                                                (block->rank > other->rank && gap > 15.0f));
    if (passed || (vehicle->vehicleState & 0x20))
    {
        block->overtaking = nullptr;
        block->passSide = 1;
        other->overtakenBy = nullptr;
        other->passSide = 1;
        return 0;
    }
    const Vec4 line = ahead < 5.0f ? PassLine(block, other, ridden->position) : otherAt;
    Vec4 point = AddScaled(line, other->segment->startPoint->sideDirection, block->passSide != 1 ? -room : room);
    if (entityMindHuman_util_helper_822D0D08(block->aimSegment, &point) && Common_util_82206CB0(other->entity) &&
        drive->overtakingTime > 0.5f && block->rank > other->rank)
    {
        block->overtaking = nullptr;
        block->passSide = 0;
        other->overtakenBy = nullptr;
        other->passSide = 0;
        return 0;
    }
    return passBeside(line, point);
}

// 0x8224D778
int32_t entityMindHuman_util_helper_8224D778(Entity_AC4* mind, WorldPath* path, WorldPathFollower* block,
                                             MindDrive* drive, MindSteer* steer, float look)
{
    Entity* const entity = mind->entity;
    Entity* const vehicle = steer->vehicle;
    if (drive->obstacleDelay != 0.0f)
    {
        drive->obstacleDelay = std::max(drive->obstacleDelay - vehicle->frameTime, 0.0f);
        if (drive->obstacleDelay == 0.0f)
            entityStrategySpringBreak_util(vehicle, 26);
    }

    Vec4 middle = vehicle->capsuleBase;
    middle.y += vehicle->capsuleHeight * 0.5f;
    const Vec4 from = entity_strategy::TransformPoint(middle, vehicle->transform);
    const float radius = VehicleRadius(vehicle);
    const Vec4& ahead = steer->pathPoint;
    entity->hasLookAhead = 1;
    entity->lookAheadMin = Vec4{ahead.x - look, ahead.y - look, ahead.z - look, 0.0f};
    entity->lookAheadMax = Vec4{ahead.x + look, ahead.y + look, ahead.z + look, 0.0f};

    // Those too light to matter or behind it don't count.
    InlineArray& list = entity->obstacles;
    const Vec4 toAhead = Vec3_Normalize(Sub(ahead, from));
    for (Entity_DF8* record = InlineArray_Begin<Entity_DF8>(list); record < InlineArray_End<Entity_DF8>(list);)
    {
        if ((record->mass != 0.0f && record->mass / vehicle->mass < 0.02f) ||
            Dot3(toAhead, Vec3_Normalize(Sub(record->base, from))) < 0.0f)
            InlineArray_Remove(&list, record);
        else
            ++record;
    }

    Entity_DF8* best = nullptr;
    float bestDistance = 0.0f;
    for (Entity_DF8* record = InlineArray_Begin<Entity_DF8>(list); record < InlineArray_End<Entity_DF8>(list); ++record)
    {
        const Vec4 to = AddScaled(ahead, toAhead, record->radius * 2.0f);
        Vec4 first;
        Vec4 second;
        if (!entityMindHuman_util_helper_8224E018(from, to, record->base, record->radius + radius, record->height, &first,
                                                  &second))
            continue;
        const float distance = entity_strategy::DistanceSq(from, first);
        if (!best || bestDistance >= distance)
        {
            best = record;
            bestDistance = distance;
        }
    }
    if (!best)
        return 0;

    WorldPathSegment* segment = entityMindHuman_util_helper_82235ED8(path, block->segment, best->base);
    if (!segment)
        segment = block->segment;
    entityMindHuman_util_helper_82538DA8(steer, &list, best, 1);
    const Vec4 across = Vec3_Normalize(Vec3_Cross(toAhead, kUp));
    const float beside = Dot3(Vec3_Normalize(Sub(best->base, from)), across) > 0.0f ? -1.0f : 1.0f;
    Vec4 point = AddScaled(best->base, across, beside * (best->radius + radius));
    point.y = segment->vf4(0.5f);
    WorldPathSegment* on = entityMindHuman_util_helper_82235ED8(path, segment, point);
    if (!on || !on->vf3(point, 4.0f))
    {
        // There's no room on that side: the one with more, all the obstacles merged.
        entityMindHuman_util_helper_82538DA8(steer, &list, best, 0);
        const WorldPathSegment* const under = block->segment;
        const bool first = Dot3(best->base, under->sideNormal) - under->sideDistance >=
                           Dot3(best->base, under->otherSideNormal) - under->otherSideDistance;
        const float side = Dot3(across, first ? under->otherSideNormal : under->sideNormal) > 0.0f ? 1.0f : -1.0f;
        point = AddScaled(best->base, across, side * (best->radius + radius));
        point.y = under->vf4(0.5f);
        on = entityMindHuman_util_helper_82235ED8(path, block->segment, point);
        if (!on || !on->vf3(point, 4.0f))
        {
            if (steer->speed > 50.0f && std::fabs(drive->movingYawError) < 0.08726646f &&
                bestDistance < best->radius * best->radius)
            {
                for (Entity_1498* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
                    if ((entry->flags & 4) && entry->block->kind == 26)
                        Common_util_8260FC20(entry->block, vehicle, 0);
                drive->obstacleDelay = 0.5f;
            }
            return 0;
        }
    }

    Vec4 toPoint = Sub(point, from);
    WorldPathSegment* hit = nullptr;
    if (!entityMindHuman_shared_821E0498(block->segment, on, &hit, from, point))
    {
        point = AcrossEnd(hit, block->pathBlend);
        toPoint = Sub(point, from);
    }
    if (!entityMindHuman_shared_82539100(steer, on, toPoint, from, best->base, point))
        return 0;
    point = AddScaled(point, Vec3_Normalize(Flat(Sub(point, best->base))), block->aimDistance * 0.5f);
    Vec4 rest = Sub(ahead, point);
    const float distance = Distance(from, point);
    if (distance < block->aimDistance)
    {
        rest = Vec3_Normalize(rest);
        point = AddScaled(point, rest, block->aimDistance - distance);
    }
    SteerAround(steer, point, toPoint, rest, from);
    return 1;
}

// 0x822D04D8
WorldPathFollower* entityMindHuman_util_helper_822D04D8(const WorldPath* path, const WorldPathFollower* block)
{
    const float own = block->distance - static_cast<float>(block->lapCount) * path->length;
    WorldPathFollower* ahead = nullptr;
    WorldPathFollower* first = nullptr;
    float aheadAt = 0.0f;
    float firstAt = path->length;
    for (WorldPathFollower** entry = InlineArray_Begin<WorldPathFollower*>(path->followers);
         entry != InlineArray_End<WorldPathFollower*>(path->followers); ++entry)
    {
        WorldPathFollower* const other = *entry;
        if (other == block)
            continue;
        const float at = other->distance - static_cast<float>(other->lapCount) * path->length;
        if (at > own && (!ahead || at < aheadAt))
        {
            ahead = other;
            aheadAt = at;
        }
        if (path->lapCount != 1 && at < firstAt)
        {
            first = other;
            firstAt = at;
        }
    }
    if (!ahead && first && (first->lapCount < block->lapCount || block->distance - first->distance > 50.0f))
        return first;
    return ahead;
}

// 0x822D0D08
int32_t entityMindHuman_util_helper_822D0D08(const WorldPathSegment* segment, Vec4* point)
{
    float side;
    if (Dot3(segment->sideNormal, *point) - segment->sideDistance < 4.0f)
        side = -1.0f;
    else if (Dot3(segment->otherSideNormal, *point) - segment->otherSideDistance < 4.0f)
        side = 1.0f;
    else
        return 0;
    const float t = segment->vf2(*point);
    const WorldPathPoint* const a = segment->startPoint;
    const WorldPathPoint* const b = segment->endPoint;
    const Vec4 base = AddScaled(a->position, segment->direction, segment->length * t);
    const float half = (b->halfWidth - a->halfWidth) * t + a->halfWidth;
    *point = AddScaled(base, Lerp(a->sideDirection, b->sideDirection, t), side * (half - 4.0f));
    return 1;
}

// 0x82539100
bool entityMindHuman_shared_82539100(const MindSteer* steer, const WorldPathSegment* segment, const Vec4& toAim,
                                     const Vec4& position, const Vec4& around, const Vec4& aim)
{
    if (Dot3(toAim, toAim) < 16.0f || (segment && segment->vf2(position) > segment->vf2(aim)))
        return false;
    const Vec4 side = Vec3_Normalize(Vec3_Cross(Vec3_Normalize(Sub(around, position)), kUp));
    const float now = Dot3(side, Vec3_Normalize(Flat(steer->toAimPoint)));
    const float then = Dot3(side, Vec3_Normalize(Flat(toAim)));
    return SignDiffers(now, then) || std::fabs(now) <= std::fabs(then);
}

// 0x82235ED8
WorldPathSegment* entityMindHuman_util_helper_82235ED8(const WorldPath* path, WorldPathSegment* segment,
                                                    const Vec4& position)
{
    if (segment)
        return World_util_822D05E8(path, segment, 7, position);
    for (WorldPathSegment** entry = InlineArray_Begin<WorldPathSegment*>(path->segments);
         entry != InlineArray_End<WorldPathSegment*>(path->segments); ++entry)
        if ((*entry)->vf3(position, 0.0f))
            return *entry;
    return nullptr;
}

// 0x8224E018
int32_t entityMindHuman_util_helper_8224E018(const Vec4& a, const Vec4& b, const Vec4& centre, float radius,
                                             float height, Vec4* first, Vec4* second)
{
    const Vec4 delta = Sub(b, a);
    const Vec4 out = Sub(a, centre);
    const float lengthSq = delta.x * delta.x + delta.z * delta.z;
    const float top = centre.y + height;
    if (lengthSq == 0.0f)
    {
        // Straight up or down.
        if (out.x * out.x + out.z * out.z >= radius * radius)
            return 0;
        if (a.y < centre.y && b.y > centre.y)
        {
            *first = centre;
            *second = Vec4{centre.x, top, centre.z, 0.0f};
            return 1;
        }
        if (a.y <= top || b.y >= top)
            return 0;
        *first = Vec4{centre.x, top, centre.z, 0.0f};
        *second = centre;
        return 1;
    }
    const Vec4 direction = Vec3_Normalize(delta);
    const float along = out.x * direction.x + out.z * direction.z;
    const float root = along * along - (out.x * out.x + out.z * out.z - radius * radius);
    if (root <= 0.0f)
        return 0;
    const float half = std::sqrt(root);
    const float length = std::sqrt(lengthSq);
    float in = (-along - half) / length;
    float leave = (half - along) / length;
    if ((in < 0.0f && leave < 0.0f) || (in > 1.0f && leave > 1.0f))
        return 0;
    in = std::max(in, 0.0f);
    leave = std::min(leave, 1.0f);
    *first = AddScaled(a, delta, in);
    *second = AddScaled(a, delta, leave);
    return (first->y >= centre.y && first->y < top) || (second->y >= centre.y && second->y < top);
}

// 0x82538DA8
int32_t entityMindHuman_util_helper_82538DA8(const MindSteer* steer, InlineArray* list, Entity_DF8* best,
                                             int32_t sameSide)
{
    const Entity* const vehicle = steer->vehicle;
    Vec4 middle = vehicle->capsuleBase;
    middle.y += vehicle->capsuleHeight * 0.5f;
    const Vec4 from = entity_strategy::TransformPoint(middle, vehicle->transform);
    const Vec4 toAhead = Vec3_Normalize(Sub(steer->pathPoint, from));
    const float gap = VehicleWidth(vehicle);
    Vec4 side{};
    bool fresh = true;
    bool merged;
    do
    {
        merged = false;
        for (Entity_DF8* record = InlineArray_Begin<Entity_DF8>(*list); record < InlineArray_End<Entity_DF8>(*list);
             ++record)
        {
            if (record == best || record->isMerged)
                continue;
            const Vec4 delta = Sub(record->base, best->base);
            const float distance = actor_state::LengthXZ(delta);
            const float top = record->height + record->base.y;
            if (distance > best->radius + record->radius + gap || top < best->base.y)
                continue;
            if (sameSide)
            {
                const Vec4 direction = Vec3_Normalize(Sub(record->base, from));
                if (fresh)
                {
                    side = Vec3_Normalize(Vec3_Cross(Vec3_Normalize(Sub(best->base, from)), kUp));
                    fresh = false;
                }
                if (SignDiffers(Dot3(side, toAhead), Dot3(side, direction)))
                    continue;
            }
            const float extra = (record->radius + distance - best->radius) * 0.5f;
            if (extra > 0.0f)
            {
                if (best->radius + extra > 20.0f)
                    continue;
                best->base = AddScaled(best->base, Vec3_Normalize(delta), extra);
                best->base.y = std::min(best->base.y, record->base.y);
                best->radius += extra;
                best->height = std::max(best->base.y + best->height, top) - best->base.y;
                fresh = true;
            }
            best->mass = std::max(best->mass, record->mass);
            record->isMerged = 1;
            best->isMerged = 1;
            merged = true;
        }
    } while (merged);
    return best->isMerged;
}

// 0x825398F8
void entityMindHuman_shared_825398F8(MindDrive* drive, const MindSteer* steer, WorldPad* pad, float speed)
{
    float turn[2] = {0.0f, 0.0f};
    const Entity* const buggy = steer->buggy;
    if (!buggy || buggy->buggyKind == 1)
    {
        entityMindHuman_shared_helper_82539B50(drive, steer, turn);
    }
    else if (buggy->buggyKind == 3)
    {
        entityMindHuman_shared_helper_82539CB8(drive, steer, turn);
    }
    else if (buggy->buggyKind < 3)
    {
        drive->movingYawError = WrapPi(steer->movingYaw - drive->previousAimYaw);
        drive->previousAimYaw = steer->aimYaw;
    }
    // The Xbox takes the buggy's frame here even without one, which only 82539640 gives it.
    if (!buggy)
        return;
    const Vec4 forward = AddScaled(Vec4{}, buggy->transform.r[2], 1.0f / (buggy->modelScale * buggy->scaleZ));
    Vec4 direction = WorldHook7_util(forward, -steer->yawError);
    const float pitch = -direction.y;
    direction = Vec3_Normalize(Flat(direction));
    float x = direction.z * speed;
    float y = direction.x * speed;
    const float lengthSq = x * x + y * y;
    if (lengthSq != 0.0f && lengthSq < 0.010020011f)
    {
        // As far as the stick's dead zone at least.
        const float scale = 0.1001f / std::sqrt(lengthSq);
        x *= scale;
        y *= scale;
    }
    PadSample& sample = WriteSample(pad);
    sample.leftX = x;
    sample.leftY = y;
    sample.rightX = 0.0f;
    sample.rightY = pitch;
}

// 0x82539B50
void entityMindHuman_shared_helper_82539B50(MindDrive* drive, const MindSteer* steer, float* out)
{
    float pitch = 0.0f;
    Vector3_PitchAngle(&pitch, steer->stepMove);
    const float pitchError = WrapPi(pitch - drive->previousAimPitch);
    out[1] = Math_Remap(WrapPi(pitchError - drive->pitchError) / steer->timeStep * 0.5f + pitchError * 1.5f, -kHalfPi, kHalfPi,
                        1.0f, -1.0f);
    drive->previousAimPitch = steer->aimPitch;
    drive->pitchError = pitchError;
    const float yawError = WrapPi(steer->movingYaw - drive->previousAimYaw);
    out[0] = Math_Remap(WrapPi(yawError - drive->movingYawError) / steer->timeStep * 1.45f + yawError * 1.2f, -kHalfPi, kHalfPi,
                        -1.0f, 1.0f);
    drive->previousAimYaw = steer->aimYaw;
    drive->movingYawError = yawError;
}

// 0x82539CB8
void entityMindHuman_shared_helper_82539CB8(MindDrive* drive, const MindSteer* steer, float* out)
{
    const float yaw = steer->movingYaw == 0.0f ? steer->facingYaw : steer->movingYaw;
    const float error = WrapPi(yaw - drive->previousAimYaw);
    out[0] = Math_Remap(WrapPi(error - drive->movingYawError) / steer->timeStep * 1.45f + error * 0.7f, -kQuarterPi, kQuarterPi,
                        -1.0f, 1.0f);
    drive->previousAimYaw = steer->aimYaw;
    drive->movingYawError = error;
}

// 0x8253A160
void entityMindHuman_util_8253A160(MindDrive* drive, const MindSteer* steer, WorldPad* pad, float limit)
{
    Entity* const vehicle = steer->vehicle;
    float throttle = 1.0f;
    float brake = 0.0f;
    float stick[2] = {0.0f, 0.0f};
    if (vehicle->specospyAction)
    {
        auto* const action = reinterpret_cast<Entity_156C*>(vehicle->specospyAction);
        const float error = WrapPi(steer->facingYaw - drive->previousAimYaw);
        const float turn = Math_Remap(WrapPi(error - drive->movingYawError) / steer->timeStep * 0.75f + error * 1.4f, -kQuarterPi,
                                      kQuarterPi, 1.0f, -1.0f);
        drive->previousAimYaw = steer->aimYaw;
        drive->movingYawError = error;
        action->yaw = turn;
        stick[0] = -turn;
        const float below = steer->wantedHeight - vehicle->position.y;
        const float lift = Clamp1((below - drive->heightError) / steer->timeStep * 0.01f + below * 0.06f);
        drive->previousWantedHeight = steer->wantedHeight;
        drive->heightError = below;
        drive->heightErrorSum += steer->timeStep * below;
        action->lift = lift;
        entityMindHuman_util_helper_8253B228(drive, steer, &throttle, limit);
        const float strength = std::fabs(throttle) > std::fabs(lift) ? throttle : lift;
        for (Entity_1498* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
            if (entry->block->kind == 8)
                static_cast<VehicleBlockJetEngine*>(entry->block)->driverThrustShare = strength;
    }
    else
    {
        switch (steer->vehicleKind)
        {
        case 0:
            entityMindHuman_util_helper_8253A478(drive, steer, stick);
            entityMindHuman_util_helper_8253A5C0(drive, steer, &throttle, &brake, limit);
            break;
        case 1:
            if (FlightMode(vehicle) == 1)
            {
                entityMindHuman_util_helper_8253A8A8(drive, steer, stick);
                entityMindHuman_util_helper_8253AA38(drive, steer, &throttle, &brake, limit);
            }
            else
            {
                entityMindHuman_util_helper_8253AC00(drive, steer, stick, limit);
                entityMindHuman_util_helper_8253ADC8(drive, steer, &throttle, &brake);
            }
            break;
        case 2:
            entityMindHuman_util_helper_8253AF10(drive, steer, stick);
            entityMindHuman_util_helper_8253B050(drive, steer, &throttle, &brake, std::max(limit, 0.0f));
            break;
        }
        WriteSample(pad).rightTrigger = throttle;
        WriteSample(pad).leftTrigger = brake;
    }
    WriteSample(pad).leftX = stick[0];
    WriteSample(pad).leftY = stick[1];
}

// 0x8253A478
void entityMindHuman_util_helper_8253A478(MindDrive* drive, const MindSteer* steer, float* stick)
{
    const float error = WrapPi(steer->movingYaw - drive->previousAimYaw);
    float value;
    if (steer->speed > kFastEnough)
        value = error + Math_Remap(steer->speed, 30.0f, 100.0f, 0.0f, 0.0f) * WrapPi(error - drive->movingYawError) / steer->timeStep;
    else
        value = WrapPi(steer->facingYaw - steer->aimYaw);
    const float most = steer->vehicle->steeringAngles[0];
    stick[0] = Math_Remap(value, -most, most, -1.0f, 1.0f);
    stick[1] = 0.0f;
    if (steer->speed < -0.1f)
        stick[0] = -stick[0];
    drive->previousAimYaw = steer->aimYaw;
    drive->movingYawError = error;
}

// 0x8253A5C0
void entityMindHuman_util_helper_8253A5C0(MindDrive* drive, const MindSteer* steer, float* throttle, float* brake,
                                          float limit)
{
    Entity* const vehicle = steer->vehicle;
    const float turn = TurnAhead(steer);
    VehicleMessageFriction message{{kVehicleMsgGetCombinedFriction}, 0, 0.0f};
    Vehicle_BroadcastMessageToBlocks(vehicle, &message, 32);
    if ((vehicle->vehicleState & kFlippedFlags) && message.wheelsOnGround < vehicle->wheelCount)
        drive->wheelsOffTime += steer->timeStep;
    else
        drive->wheelsOffTime = 0.0f;

    float speed = 0.0f;
    if (message.wheelsOnGround || !vehicle->wheelCount)
    {
        if (drive->isReversing)
            speed = -20.0f;
        else if (turn <= 1.7453292e-6f)
            speed = 300.0f;
        else
            speed = TurnSpeed(steer, turn, message.wheelsOnGround ? message.totalFriction / static_cast<float>(message.wheelsOnGround) : 0.8f);
    }
    drive->turnSpeedLimit = speed;
    const float most = limit != 0.0f && limit < speed ? limit : speed;
    const float wanted = ScaledSpeed(steer, speed, most);
    const float error = drive->wantedSpeed - steer->speed; // the speed of the step before
    const float value = SpeedControl(drive, steer, error, 20.0f, 0.05f, 0.0f, 0.05f);
    drive->wantedSpeed = wanted;
    PutThrottle(value, throttle, brake);
}

// 0x8253A8A8
void entityMindHuman_util_helper_8253A8A8(MindDrive* drive, const MindSteer* steer, float* stick)
{
    float pitch = 0.0f;
    Vector3_PitchAngle(&pitch, steer->stepMove);
    const float pitchError = WrapPi(pitch - drive->previousAimPitch);
    stick[1] = Math_Remap(WrapPi(pitchError - drive->pitchError) / steer->timeStep * 0.1f + pitchError * 0.5f, -0.17453292f,
                          0.17453292f, 1.0f, -1.0f);
    drive->previousAimPitch = steer->aimPitch;
    drive->pitchError = pitchError;
    const float error = WrapPi(steer->movingYaw - drive->previousAimYaw);
    const float value = (steer->vehicle->vehicleState & kFlippedFlags)
                            ? error
                            : error * 1.2f + WrapPi(error - drive->movingYawError) / steer->timeStep * 0.5f;
    stick[0] = Math_Remap(value, -0.5235988f, 0.5235988f, -0.95f, 0.95f);
    drive->previousAimYaw = steer->aimYaw;
    drive->movingYawError = error;
}

// 0x8253AA38
void entityMindHuman_util_helper_8253AA38(MindDrive* drive, const MindSteer* steer, float* throttle, float* brake,
                                          float limit)
{
    const float speed = drive->isReversing ? -20.0f : TurnSpeed(steer, TurnAhead(steer), 1.0f) * 1.25f;
    drive->turnSpeedLimit = speed;
    const float wanted = ScaledSpeed(steer, speed, limit != 0.0f ? std::min(speed, limit) : speed);
    const float error = drive->wantedSpeed - steer->speed;
    // What it was is held within what the throttle can do as the sum starts over.
    if (drive->speedErrorSum != 0.0f && SignDiffers(drive->speedError, error))
        drive->speedErrorSum = (drive->throttle - Clamp1(drive->throttleRatePart + drive->throttleGainPart)) * 100.0f;
    const float value = Clamp1(drive->speedErrorSum * 0.01f + (error - drive->speedError) / steer->timeStep * 0.0f + error * 0.1f);
    drive->speedError = error;
    drive->wantedSpeed = wanted;
    drive->speedErrorSum += steer->timeStep * error;
    drive->throttleGainPart = error * 0.1f;
    drive->throttleRatePart = 0.0f;
    drive->throttle = value;
    PutThrottle(value, throttle, brake);
}

// 0x8253AC00
void entityMindHuman_util_helper_8253AC00(MindDrive* drive, const MindSteer* steer, float* stick, float limit)
{
    const float yawError = WrapPi(MovingYaw(steer) - drive->previousAimYaw);
    stick[0] = Clamp1(yawError);
    drive->previousAimYaw = steer->aimYaw;
    drive->movingYawError = yawError;
    if (limit == 0.0f)
    {
        stick[1] = drive->isReversing ? -0.5f : 0.5f;
        return;
    }
    const float error = limit - steer->speed;
    if (drive->speedErrorSum != 0.0f && SignDiffers(drive->speedError, error))
        drive->speedErrorSum = (drive->helicopterPitch - drive->helicopterGainPart - drive->helicopterRatePart) * 100.0f;
    const float rate = (error - drive->speedError) / steer->timeStep * 0.02f;
    float value = Clamp1(drive->speedErrorSum * 0.01f + rate + error * 0.05f);
    if (drive->isReversing)
        value = -value;
    stick[1] = value;
    drive->wantedSpeed = limit;
    drive->speedError = error;
    drive->speedErrorSum += steer->timeStep * error;
    drive->helicopterPitch = value;
    drive->helicopterGainPart = error * 0.05f;
    drive->helicopterRatePart = rate;
}

// 0x8253ADC8
void entityMindHuman_util_helper_8253ADC8(MindDrive* drive, const MindSteer* steer, float* throttle, float* brake)
{
    const float below = steer->wantedHeight - steer->vehicle->position.y;
    if (drive->heightErrorSum != 0.0f && SignDiffers(below, drive->heightError))
        drive->heightErrorSum = (drive->throttle - drive->throttleGainPart - drive->throttleRatePart) * 500.0f;
    if (drive->heightErrorSum == 0.0f)
        drive->heightErrorSum = 175.0f;
    const float rate = (below - drive->heightError) / steer->timeStep * 0.0425f;
    const float value = std::clamp(drive->heightErrorSum * 0.002f + rate + below * 0.03f,
                                   (steer->vehicle->vehicleState & 0x400) ? 0.0f : 0.35f, 1.0f);
    drive->previousWantedHeight = steer->wantedHeight;
    drive->heightError = below;
    drive->heightErrorSum += below * steer->timeStep;
    drive->throttle = value;
    drive->throttleGainPart = below * 0.03f;
    drive->throttleRatePart = rate;
    if (value < 0.0f)
    {
        *throttle = 0.0f;
        *brake = std::fabs(value) * 0.5f;
    }
    else
    {
        *throttle = value;
    }
}

// 0x8253AF10
void entityMindHuman_util_helper_8253AF10(MindDrive* drive, const MindSteer* steer, float* stick)
{
    float most = kQuarterPi;
    auto* const boat = steer->vehicle ? static_cast<VehicleBoat1068*>(steer->vehicle->controllers[2]) : nullptr;
    if (boat)
    {
        if (!boat->hasTuning)
            Class82003548_util(boat);
        most = Math_Remap(steer->speed, boat->tuning.lowTurnSpeed, boat->tuning.highTurnSpeed, boat->tuning.lowSpeedTurn, boat->tuning.highSpeedTurn);
    }
    const float error = WrapPi(steer->movingYaw - drive->previousAimYaw);
    const float value = Math_Remap(WrapPi(error - drive->movingYawError) / steer->timeStep * 0.25f + error * 0.4f, -most, most, -1.0f,
                                   1.0f);
    stick[0] = steer->speed < -0.1f ? -value : value;
    drive->previousAimYaw = steer->aimYaw;
    drive->movingYawError = error;
}

// 0x8253B050
void entityMindHuman_util_helper_8253B050(MindDrive* drive, const MindSteer* steer, float* throttle, float* brake,
                                          float limit)
{
    const float speed = steer->wantedHeight + 10.0f >= steer->vehicle->position.y
                            ? TurnSpeed(steer, TurnAhead(steer), 0.4f) * 1.25f
                            : 0.0f;
    drive->turnSpeedLimit = speed;
    const float wanted = ScaledSpeed(steer, speed, limit != 0.0f ? std::min(speed, limit) : speed);
    const float error = drive->wantedSpeed - steer->speed;
    const float value = SpeedControl(drive, steer, error, 250.0f, 0.004f, 0.02f, 0.04f);
    drive->wantedSpeed = wanted;
    PutThrottle(value, throttle, brake);
}

// 0x8253B228
void entityMindHuman_util_helper_8253B228(MindDrive* drive, const MindSteer* steer, float* throttle, float limit)
{
    Entity* const vehicle = steer->vehicle;
    float speed = limit;
    if (drive->isReversing)
        speed = limit == 0.0f ? -25.0f : std::max(-limit, -25.0f);
    if (speed == 0.0f)
    {
        const float* const angles = vehicle->steeringAngles;
        const float* const speeds = vehicle->steeringSpeeds;
        const float off = std::fabs(steer->yawError);
        float top = 10000.0f;
        if (off > angles[4])
        {
            int32_t i = 3;
            while (i >= 0 && off >= angles[i])
                --i;
            top = i < 0 ? speeds[0] : Math_Remap(off, angles[i], angles[i + 1], speeds[i], speeds[i + 1]);
        }
        speed = std::min(TurnSpeed(steer, TurnAhead(steer), 0.8f), std::max(top, 20.0f));
    }
    if (steer->pathSpeedLimit != 0.0f && speed > steer->pathSpeedLimit)
        speed = steer->pathSpeedLimit;
    const float value = SpeedControl(drive, steer, speed - steer->speed, 200.0f, 0.005f, 0.01f, 0.03f);
    drive->wantedSpeed = speed;
    *throttle = value;
    auto* const action = reinterpret_cast<Entity_156C*>(vehicle->specospyAction);
    action->throttle = value;
    action->hasInput = 1;
    action->stepsWithoutInput = 0;
}
