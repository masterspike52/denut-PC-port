#include "game/entity_mind_human.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <iterator>

#include "core/caff.h"
#include "core/inline_array.h"
#include "game/actor_body.h"
#include "game/actor_drone.h"
#include "game/camera_modes.h"
#include "game/entity_math.h"
#include "game/entity_mind_common.h"
#include "game/entity_mind_drive.h"
#include "game/entity_mind_flight.h"
#include "game/entity_mind_navigation.h"
#include "game/entity_mind_player.h"
#include "game/entity_strategy.h"
#include "game/input.h"
#include "game/level_elements.h"
#include "game/level_shapes.h"
#include "game/object_grid.h"
#include "game/script_conditions.h"
#include "game/state_common.h"
#include "game/target_search.h"
#include "game/vehicle_spawn.h"

using actor_state::Flag;
using camera_modes::Add;
using camera_modes::Scale;
using camera_modes::WrapPi;
using entity_mind::Destination;
using entity_mind::Flat;
using entity_mind::Forward;
using entity_mind::LoadVec;
using entity_mind::PushStick;
using entity_mind::PushSticks;
using entity_mind::SetDestination;
using entity_mind::SetupPosition;
using entity_mind::StoreVec;
using entity_mind::WalkByGoal;
using entity_mind::WriteSample;
using entity_strategy::AddScaled;
using entity_strategy::CountDown;
using entity_strategy::DistanceSq;
using entity_strategy::Dot3;
using entity_strategy::RandomBetween;
using entity_strategy::Sub;

namespace
{
constexpr int32_t kStateJump = 79;         // actorBodyStateId_Jump
constexpr int32_t kStateLeapOutOfWay = 91; // actorBodyStateId_LeapOutOfWay
constexpr int32_t kStateLedgeGrab = 92;    // actorBodyStateId_LedgeGrab
constexpr int32_t kStateWalkPanic = 148;   // actorBodyStateId_WalkPanic
constexpr uint32_t kButtonJump = 0x1000;
constexpr float kFindAgain = 2.0f; // how often fleeing looks for another way
constexpr Vec4 kUp{0.0f, 1.0f, 0.0f, 0.0f};

float GoalFloat(ActorGoal* goal, uint32_t offset)
{
    return ActorGoal_Param<float>(goal, offset);
}

int32_t GoalInt(ActorGoal* goal, uint32_t offset)
{
    return ActorGoal_Param<int32_t>(goal, offset);
}

const char* GoalName(ActorGoal* goal, uint32_t offset)
{
    return &ActorGoal_Param<char>(goal, offset);
}

const ActorBodyClass* BodyClass(const EntityAC8* body)
{
    return reinterpret_cast<const ActorBodyClass*>(body->objectClass);
}

// Whether nothing keeps the body from being steered.
bool CanBeSteered(const EntityAC8* body)
{
    return !body->noInputThisStep && !body->noInputCount && !(body->noInputTime > 0.0f);
}

bool HasAgent(const Entity* entity)
{
    return entity->navigation && entity->navigation->holder && entity->navigation->holder->agent;
}

PathEngineContext* Context(const Entity* entity)
{
    return MindNavigation_Context(entity->world->navigation.setup, entity);
}

bool HasState(const EntityAC8* body, int32_t state)
{
    return body->states.states && Common_util_821C5540(&body->states, state);
}

// Its mind's target, which the evading goals go by.
const TargetBox* TargetOf(const Entity* entity)
{
    return entity->mind ? entity->mind->target : nullptr;
}

// How far it is from what the box holds, their radii left out.
float GapToBox(const Entity* entity, const TargetBox* box)
{
    const float distance = entity_strategy::Distance(entity->position, box->shape.base);
    return std::max(distance - (entity_strategy::Radius(entity) + box->shape.radius), 0.0f);
}

float WideRadius(const Entity* entity)
{
    return entity->modelScale * entity->sphereRadius * entity->scaleZ;
}

// Scales the left stick to the length, at rest leaving it so.
void SetStickLength(WorldPad* pad, float length)
{
    PadSample& sample = WriteSample(pad);
    const float lengthSq = sample.leftY * sample.leftY + sample.leftX * sample.leftX;
    if (lengthSq == 0.0f)
        return;
    const float scale = length / std::sqrt(lengthSq);
    sample.leftX *= scale;
    sample.leftY *= scale;
}

// Changes to the state unless it's 0; the goals that do are done either way.
int32_t EnterState(EntityAC8* body, int32_t state)
{
    if (state)
        Common_util_822495A8(body, state);
    return kActorGoalDone;
}

// What the goals that take the plainest way there walk by.
int32_t WalkPlainly(Entity_AC4* mind, WorldPad* pad, const Vec4* point, float arrive, float slow, uint32_t mask)
{
    return entityMindHuman_util_8224A3D0(mind, pad, point, arrive, slow, 1.0f, nullptr, 0, mask, 0, 2.0f, 1.0f, 5.0f,
                                         2.5f, 5.0f, 0, 0, 0.0f, 0.0f, 0.0f);
}

// The yaw the evading goals keep: up to 30 degrees either way off the way from what they flee, half of it turned.
void TurnAway(const Entity* entity, const Vec4& from, const Vec4& point, float* yaw)
{
    constexpr float kSpread = 60.0f;
    constexpr float kHalfSpread = 0.52359879f;
    float toOther = 0.0f;
    float toPoint = 0.0f;
    Vector3_ToYaw(&toOther, Sub(from, entity->position));
    const float turn = actor_state::Random() * kSpread * entity_mind::kDegrees;
    Vector3_ToYaw(&toPoint, Sub(point, entity->position));
    const float off = WrapPi(turn + (toOther + entity_mind::kPi) - kHalfSpread - toPoint);
    *yaw = WrapPi(off * 0.5f + toPoint);
}

int32_t FlyTo(Entity_AC4* mind, ActorGoal* goal, uint32_t state, uint32_t arrive, uint32_t slow, uint32_t top,
              uint32_t group, int32_t sameCylinder)
{
    const Vec4 point = Destination(mind);
    if (GoalInt(goal, group))
        return entityMindHuman_Slot7_helper_823A42B8(mind, &point, GoalFloat(goal, arrive), GoalFloat(goal, slow),
                                                     GoalFloat(goal, top), &ActorGoal_Param<MindFlock>(goal, state),
                                                     sameCylinder);
    return entityMindHuman_Slot7_helper_823A4178(mind, &point, GoalFloat(goal, arrive), GoalFloat(goal, slow),
                                                 GoalFloat(goal, top));
}

// A warp waits for warpStage to come to 0, once it has moved the entity there itself.
int32_t WarpToDestination(Entity_AC4* mind, ActorGoal* goal, Entity* entity, const GameWorld* world)
{
    constexpr int32_t kWarpFlag = 5;
    int32_t& started = ActorGoal_Param<int32_t>(goal, 0x1C);
    if (started)
    {
        if (entity->warpStage == -1)
            return kActorGoalRunning;
        if (entity->warpStage)
            return kActorGoalDone;
        entity->isWarpWaiting = 0;
        WorldMessageGoalFlagSet message;
        WorldMessage_Init(&message, kObjMsgActorGoalFlagSet);
        message.goalFlag = kWarpFlag;
        actor_state::Send(entity, &message);
        return message.clearsGoals ? kActorGoalClearAll : kActorGoalFailed;
    }
    Vec4 point = Destination(mind);
    float angles[3];
    std::copy(std::begin(entity->placedAngles), std::end(entity->placedAngles), angles);
    if (mind->destinationId)
    {
        if (const LevelElement* const element =
                LevelElements_FindById(world->elementLists, static_cast<uint16_t>(mind->destinationId)))
        {
            point = Vec4{element->position[0], element->position[1], element->position[2], 0.0f};
            std::copy(element->anglesAndScale, element->anglesAndScale + 3, angles);
            std::copy(element->position, element->position + 3, entity->placedPosition);
            std::copy(angles, angles + 3, entity->placedAngles);
        }
        mind->destinationId = 0;
    }
    point.y += WideRadius(entity) * 0.1f;
    Common_util_823D0C48(entity, &point, angles, nullptr, 0, GoalInt(goal, 0x18) != 0);
    started = 1;
    return kActorGoalRunning;
}

struct MarkerSearch
{
    uint32_t kind;     // 0x00, the kind
    float minDistance; // 0x04, the least distance
    float maxDistance; // 0x08, and the most
    Vec4 origin;       // 0x10, from here
    InlineArray found; // 0x20, what's found, pointers
};
} // namespace

// 0x8243BD98
void entityMindHuman_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityMindHuman);
    sizes->paramsSize = sizeof(EntityMindHumanParams);
}

// 0x8243BDB0
const ObjectClass* EntityMindHuman_GetClass()
{
    static const ActorMindClass objectClass = {{entityMindHuman_GetSize, entityMindHuman_Init, ObjectClass_DoNothing,
                                                entityMindHuman_HandleMessage, nullptr},
                                               entityMindHuman_Slot5,
                                               ObjectClass_DoNothing,
                                               entityMindHuman_Slot7,
                                               entityMindHuman_Slot8,
                                               actorMind_Slot9};
    return &objectClass;
}

// 0x8243C128
int32_t entityMindHuman_Init(Object* object, const ObjCreateParams* createParams)
{
    auto* const mind = static_cast<EntityMindHuman*>(object);
    const auto* const params = static_cast<const EntityMindHumanParams*>(createParams);
    mind->unk1A0 = params->unkA8;
    mind->unk1A4 = params->unkAC;
    return 1;
}

// 0x82226320
void entityMindHuman_HandleMessage(Object* object, void* message)
{
    actorMind_HandleMessage(object, message);
}

// 0x82220980. The right stick follows its target while it can.
void entityMindHuman_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld* world, WorldPad* pad)
{
    auto* const mind = static_cast<Entity_AC4*>(object);
    actorMind_Slot5(object, body, entity, world, pad);
    if (mind->target && body->physicsKind != 1 && body->attackingCount)
    {
        float yaw = 0.0f;
        Vector3_ToYaw(&yaw, Sub(mind->target->shape.base, entity->position));
        float sine;
        float cosine;
        Math_SinCos(yaw, &sine, &cosine);
        PadSample& sample = WriteSample(pad);
        sample.rightX = cosine;
        sample.rightY = sine;
    }
    if (!body->attackingCount)
        mind->secondTarget = nullptr;
}

// 0x82203B88
int32_t entityMindHuman_Slot7(Object* object, ActorGoal* goal, EntityAC8* body, Entity* entity, WorldPad* pad,
                              GameWorld* world)
{
    auto* const mind = static_cast<Entity_AC4*>(object);
    switch (goal->type)
    {
    case kActorGoalAimAtTarget:
        return entityMindHuman_Slot7_helper_82437230(mind, goal);
    case kActorGoalAttackTarget:
        return kActorGoalFailed;
    case kActorGoalCelebrateIfFlag:
        if (!Flag(body, actor_state::FlagByName(GoalName(goal, 0x18))))
            return kActorGoalDone;
        if (actor_state::Random() > GoalFloat(goal, 0x58))
            return kActorGoalDone;
        return EnterState(body, BodyClass(body)->getCheerState(body));
    case kActorGoalCelebrate:
        return EnterState(body, BodyClass(body)->getCheerState(body));
    case kActorGoalWorried:
        return EnterState(body, BodyClass(body)->getCringeState(body));
    case kActorGoalCircleTarget:
        return entityMindHuman_Slot7_helper_82437328(mind, goal);
    case kActorGoalDiveBombAtTarget:
        return entityMindHuman_Slot7_helper_82439518(mind, goal);
    case kActorGoalDriveAtTarget:
        return entityMindHuman_Slot7_helper_824375B8(mind, goal);
    case kActorGoalDriveBuggyAroundCourse:
        if (!mind->path)
            return kActorGoalFailed;
        entityMindHuman_Slot7_helper_82437E18(mind, goal, mind->pathFollower);
        return entityMindHuman_shared(mind, mind->pathFollower, &ActorGoal_Param<MindDrive>(goal, 0x28),
                                      GoalFloat(goal, 0x18));
    case kActorGoalDriveBuggyFaceTarget:
        return entityMindHuman_Slot7_helper_82437C38(mind, goal);
    case kActorGoalDriveBuggyToCourse:
        return entityMindHuman_Slot7_helper_82437B80(mind, goal);
    case kActorGoalDriveBuggyToPosition:
        return entityMindHuman_Slot7_helper_82437AD8(mind, goal);
    case kActorGoalDriveToDestination:
        return entityMindHuman_Slot7_helper_82437F80(mind, goal);
    case kActorGoalEnterVehicle:
        return entityMindHuman_Slot7_helper_8243B098(mind, goal);
    case kActorGoalEvade:
        return entityMindHuman_Slot7_helper_82438548(mind, goal);
    case kActorGoalEvadeFly:
        return entityMindHuman_Slot7_helper_82438780(mind, goal);
    case kActorGoalEvadeVehicle:
        return entityMindHuman_Slot7_helper_82438930(mind, goal);
    case kActorGoalFindTarget:
        return entityMindHuman_Slot7_helper_82437158(mind, goal);
    case kActorGoalFireWeapon:
        return entityMindHuman_Slot7_helper_8243B2C0(mind, goal);
    case kActorGoalFlyAroundCourse:
        return entityMindHuman_Slot7_helper_82439200(mind, goal);
    case kActorGoalFlyToDestination:
        if (Flag(body, kActorBodyFlagIsOnTheFloor) && !GoalInt(goal, 0x28))
            return kActorGoalFailed;
        return FlyTo(mind, goal, 0x40, 0x20, 0x24, 0x38, 0x2C, GoalInt(goal, 0x34));
    case kActorGoalFlyToPoint:
        if (Flag(body, kActorBodyFlagIsOnTheFloor) && !GoalInt(goal, 0x40))
            return kActorGoalFailed;
        return FlyTo(mind, goal, 0x58, 0x38, 0x3C, 0x50, 0x44, 0);
    case kActorGoalFlyToTarget:
        return entityMindHuman_Slot7_helper_82438F90(mind, goal);
    case kActorGoalGenerateEvasionDestination:
    {
        if (!mind->target)
            return kActorGoalFailed;
        Vec4 point;
        const int32_t result = entityMindHuman_shared_823A3638(entity, mind->target->entity, GoalFloat(goal, 0x1C), 0.0f,
                                                               1, &point);
        if (result == kActorGoalDone)
            SetDestination(mind, point);
        return result;
    }
    case kActorGoalGenerateRandomDestination:
        return entityMindHuman_Slot7_helper_8243AA10(mind, goal);
    case kActorGoalGenerateRandomDestinationInFront: // it only takes the angles and a random value
    {
        float angles[3];
        Common_util_82217FD0(entity, angles);
        actor_state::Random();
        return kActorGoalFailed;
    }
    case kActorGoalGenerateRandomFlyDestination:
        return entityMindHuman_shared_82438E20(mind, GoalInt(goal, 0x24), GoalInt(goal, 0x20), GoalInt(goal, 0x28),
                                               GoalFloat(goal, 0x1C), ActorGoal_Param<uint32_t>(goal, 0x2C));
    case kActorGoalGenerateRandomFlyDestinationCloseToTarget:
        return entityMindHuman_Slot7_helper_82438BE8(mind, goal);
    case kActorGoalGetClosestAvailableVehicle:
        return entityMindHuman_Slot7_helper_8243AFE0(mind, goal);
    case kActorGoalGetInFrontOfTarget:
        if (!mind->target)
            return kActorGoalFailed;
        return entityMindHuman_Slot7_helper_8243B8F8(entity, mind->target->entity, GoalFloat(goal, 0x20),
                                                     GoalFloat(goal, 0x24), GoalInt(goal, 0x1C));
    case kActorGoalGruntbotFlyEvadeTarget:
        return entityMindHuman_Slot7_helper_82438CC0(mind, goal);
    case kActorGoalHoverAtDestination:
        return entityMindHuman_Slot7_helper_82439B08(mind, goal);
    case kActorGoalJumpToDestinationPosition:
        return entityMindHuman_Slot7_helper_82439F50(mind, &Destination(mind), &ActorGoal_Param<MindJumpParams>(goal, 0x18),
                                                     &ActorGoal_Param<MindJumpState>(goal, 0xB0));
    case kActorGoalJumpToPoint:
    {
        const Vec4 point{GoalFloat(goal, 0xB0), GoalFloat(goal, 0xB4), GoalFloat(goal, 0xB8), 0.0f};
        return entityMindHuman_Slot7_helper_82439F50(mind, &point, &ActorGoal_Param<MindJumpParams>(goal, 0x18),
                                                     &ActorGoal_Param<MindJumpState>(goal, 0xC0));
    }
    case kActorGoalNavigateCourse:
        return UsesStr_enterdriverseat(mind, goal);
    case kActorGoalObserveTarget:
        if (!mind->target)
            return kActorGoalDone;
        if (CanBeSteered(body))
            Common_util_823A28E0(body, &mind->target->shape.base);
        return kActorGoalRunning;
    case kActorGoalPickDestinationFromMarkers:
        return entityMindHuman_Slot7_helper_8243A850(mind, goal);
    case kActorGoalReturnToSetupPosition:
    {
        const Vec4 point = SetupPosition(entity);
        const int32_t result = WalkPlainly(mind, pad, &point, 5.0f, 30.0f, ActorGoal_Param<uint32_t>(goal, 0x1C));
        if (result == kActorGoalRunning && entityMindHuman_util_8224B558(mind, &point))
            return kActorGoalDone;
        return result;
    }
    case kActorGoalReverseBuggy:
        return entityMindHuman_Slot7_helper_82246510(mind, goal);
    case kActorGoalStepInDirection:
        return entityMindHuman_Slot7_helper_8243AC88(mind, goal);
    case kActorGoalTraverseClimbPole:
        return entityMindHuman_Slot7_helper_8243AE80(mind, goal);
    case kActorGoalWalkAroundCourse:
        return entityMindHuman_Slot7_helper_82273038(mind, goal);
    case kActorGoalWalkToCourse:
        return entityMindHuman_Slot7_helper_8243B750(mind, goal);
    case kActorGoalWalkToDestination:
        return entityMindPlayer_util_8224B468(mind, goal);
    case kActorGoalWalkToPoint:
        return entityMindPlayer_util_823A3E00(mind, goal, pad);
    case kActorGoalWalkToTarget:
        return entityMindHuman_Slot7_helper(mind, goal);
    case kActorGoalWalkToVehicle:
        return entityMindHuman_Slot7_helper_8243B1B0(mind, goal);
    case kActorGoalWarpToDestination:
        return WarpToDestination(mind, goal, entity, world);
    default:
        return actorMind_Slot7(object, goal, body, entity, pad, world);
    }
}

// 0x82275BA8. The order of the random values matters.
int32_t entityMindHuman_Slot8(Object* object, ActorGoal* goal, EntityAC8* body, Entity* entity,
                              GameWorld* world)
{
    auto* const mind = static_cast<Entity_AC4*>(object);
    const int32_t result = actorMind_Slot8(object, goal, body, entity, world);
    if (result != kActorGoalRunning)
        return result;
    const TargetBox* const target = mind->target;
    const auto setFloat = [goal](uint32_t offset, float value) { ActorGoal_Param<float>(goal, offset) = value; };
    const auto setInt = [goal](uint32_t offset, int32_t value) { ActorGoal_Param<int32_t>(goal, offset) = value; };
    const auto between = [goal](uint32_t offset) {
        return RandomBetween(GoalFloat(goal, offset), GoalFloat(goal, offset + 4));
    };
    // How long until it sways the other way on its course, and how far across and up.
    const auto pickSway = [&](uint32_t time, uint32_t across, uint32_t up) {
        setFloat(time, actor_state::Random() * 2.0f + 3.0f);
        setFloat(across, actor_state::Random() * GoalFloat(goal, 0x24));
        setFloat(up, actor_state::Random() * GoalFloat(goal, 0x20));
    };
    switch (goal->type)
    {
    case kActorGoalAimAtTarget:
        setFloat(0x24, GoalFloat(goal, 0x1C));
        setFloat(0x28, GoalFloat(goal, 0x20));
        return kActorGoalDone;
    case kActorGoalCircleTarget:
    {
        const Vec4 middle = target ? entity_strategy::BoxMiddle(target) : Vec4{};
        setFloat(0x3C, entity->position.y - middle.y);
        setFloat(0x38, entity_strategy::DistanceXZ(entity->position, middle));
        return kActorGoalDone;
    }
    case kActorGoalDriveBuggyAroundCourse:
        pickSway(0xBC, 0xB0, 0xB4);
        return kActorGoalDone;
    case kActorGoalDriveToPosition:
        SetDestination(mind, Vec4{GoalFloat(goal, 0xA8), GoalFloat(goal, 0xAC), GoalFloat(goal, 0xB0), 0.0f},
                       GoalFloat(goal, 0x18));
        return kActorGoalDone;
    case kActorGoalEvade:
        setFloat(0x6C, between(0x24));
        if (!target)
            return kActorGoalFailed;
        setFloat(0x78, between(0x18));
        return kActorGoalDone;
    case kActorGoalEvadeFly:
    {
        if (!target)
            return kActorGoalFailed;
        setFloat(0x70, between(0x24));
        float yaw = 0.0f;
        Vector3_ToYaw(&yaw, Sub(target->shape.base, entity->position));
        setFloat(0x74, yaw + entity_mind::kPi);
        return kActorGoalDone;
    }
    case kActorGoalEvadeVehicle:
        if (!entity->targetVehicle)
            return kActorGoalFailed;
        setFloat(0x40, between(0x20));
        setInt(0x4C, HasState(body, kStateWalkPanic));
        setInt(0x50, HasState(body, kStateLeapOutOfWay));
        return kActorGoalDone;
    case kActorGoalFireWeapon:
        setInt(0x24, 0);
        setFloat(0x28, 0.0f);
        return kActorGoalDone;
    case kActorGoalFlyAroundCourse:
        pickSway(0x34, 0x28, 0x2C);
        return kActorGoalDone;
    case kActorGoalFlyToDestination:
        entityMindHuman_Slot8_helper(mind, &ActorGoal_Param<MindFlyState>(goal, 0x38),
                                     &ActorGoal_Param<MindFlyParams>(goal, 0x18));
        return kActorGoalDone;
    case kActorGoalFlyToPoint:
        entityMindHuman_Slot8_helper(mind, &ActorGoal_Param<MindFlyState>(goal, 0x50),
                                     &ActorGoal_Param<MindFlyParams>(goal, 0x30));
        return kActorGoalDone;
    case kActorGoalFlyToTarget:
        entityMindHuman_Slot8_helper(mind, &ActorGoal_Param<MindFlyState>(goal, 0x48),
                                     &ActorGoal_Param<MindFlyParams>(goal, 0x18));
        return kActorGoalDone;
    case kActorGoalGruntbotFlyEvadeTarget:
        actor_state::SetFlag(mind->entity->body, kActorBodyFlagIsFlockLeader);
        return kActorGoalDone;
    case kActorGoalHoverAtDestination:
        setInt(0xB0, 0);
        setFloat(0xA8, 0.0f);
        setFloat(0xAC, 0.0f);
        return kActorGoalDone;
    case kActorGoalJumpToDestinationPosition:
        entityMindHuman_Slot8_helper_8243BFD0(&ActorGoal_Param<MindJumpState>(goal, 0xB0),
                                              &ActorGoal_Param<MindJumpParams>(goal, 0x18), entity, &Destination(mind));
        return kActorGoalDone;
    case kActorGoalJumpToPoint:
    {
        const Vec4 point{GoalFloat(goal, 0xB0), GoalFloat(goal, 0xB4), GoalFloat(goal, 0xB8), 0.0f};
        entityMindHuman_Slot8_helper_8243BFD0(&ActorGoal_Param<MindJumpState>(goal, 0xC0),
                                              &ActorGoal_Param<MindJumpParams>(goal, 0x18), entity, &point);
        return kActorGoalDone;
    }
    case kActorGoalNavigateCourse:
    case kActorGoalReturnToSetupPosition:
        return kActorGoalDone;
    case kActorGoalStepInDirection:
    {
        float yaw = 0.0f;
        if (!target || GoalInt(goal, 0x28))
        {
            float angles[3];
            Common_util_82217FD0(entity, angles);
            yaw = angles[1];
        }
        else
        {
            Vector3_ToYaw(&yaw, Sub(target->shape.base, entity->position));
        }
        const float spread = GoalFloat(goal, 0x1C);
        const float turn = (spread - -spread) * actor_state::Random() + GoalFloat(goal, 0x18) - spread;
        setFloat(0x30, turn * entity_mind::kDegrees + yaw);
        return kActorGoalDone;
    }
    case kActorGoalWalkAroundCourse:
        pickSway(0x38, 0x2C, 0x30);
        return kActorGoalDone;
    case kActorGoalWalkToCourse:
    case kActorGoalWalkToVehicle:
        setFloat(0x60, between(0x18));
        return kActorGoalDone;
    case kActorGoalWalkToDestination:
        setFloat(0x64, between(0x18));
        return kActorGoalDone;
    case kActorGoalWalkToPoint:
        setFloat(0x6C, between(0x24));
        return kActorGoalDone;
    case kActorGoalWalkToTarget:
        setFloat(0xF0, between(0x18));
        setInt(0xE4, actor_state::FlagByName(GoalName(goal, 0x84)));
        return kActorGoalDone;
    default:
        return kActorGoalRunning;
    }
}

// 0x8243BFD0
void entityMindHuman_Slot8_helper_8243BFD0(MindJumpState* state, const MindJumpParams* params, const Entity* entity,
                                           const Vec4* point)
{
    constexpr float kMargin = 0.1f;
    state->endFlag = static_cast<uint32_t>(actor_state::FlagByName(params->endFlagName));
    state->keptFlag = static_cast<uint32_t>(actor_state::FlagByName(params->keptFlagName));
    const float* const from = &entity->position.x;
    const float* const to = &point->x;
    for (int32_t i = 0; i < 3; ++i)
    {
        const float half = params->boxSize[i] * 0.5f;
        state->boxMin[i] = std::min(to[i] - half, from[i]) - kMargin;
        state->boxMax[i] = std::max(to[i] + half, from[i]) + kMargin;
    }
}

// 0x8227E5F8
int32_t entityMindHuman_util_8227E5F8(Entity_AC4* mind, const char* name)
{
    const AssetId* const asset = Common_util_821B2CA8(mind, name);
    return asset ? actorMind_util_8227E720(mind, asset) : 0;
}

// 0x821BA7B8
int32_t entityMindHuman_Slot7_helper(Entity_AC4* mind, ActorGoal* goal)
{
    static constexpr int32_t kDown[] = {kActorBodyFlagIsGettingUp, kActorBodyFlagIsInKnockDown,
                                        kActorBodyFlagIsLyingOnTheFloor};
    constexpr int32_t kBeside = 0x10; // the box's flag to come to its entity's front
    constexpr float kKeepPoint = 5.0f; // how far past the point found the target may go before it finds another
    Entity* const entity = mind->entity;
    EntityAC8* const body = entity->body;
    WorldPad* const pad = entity->pad;
    const TargetBox* const target = mind->target;
    if (body->physicsKind != 1 && !entity->world->navigation.setup)
        return kActorGoalFailed;
    if (!target)
        return kActorGoalDoneForNow;
    const uint32_t flag = ActorGoal_Param<uint32_t>(goal, 0xE4);
    if (flag && !Flag(body, flag))
        return kActorGoalDone;
    if (GoalInt(goal, 0x78) && !target->kind && Common_util_821DE6D8(target->entity->body, kDown, 3))
        return kActorGoalRunning;

    Vec4 aim = target->shape.base;
    const float targetRadius = target->shape.radius;
    if (target->flags & kBeside)
    {
        float angles[3];
        Common_util_82217FD0(target->entity, angles);
        aim = Common_util_82208AE8(aim, angles[1], targetRadius * 2.0f);
    }
    const float ahead = GoalFloat(goal, 0x6C);
    if (ahead > 0.0f)
    {
        const Vec4 facing = Flat(target->velocity);
        if (!GoalInt(goal, 0x70) || Dot3(facing, Sub(aim, entity->position)) < 0.0f)
            aim = AddScaled(aim, facing, ahead);
    }
    Entity* const parent = Common_util_822179F0(target->entity);
    Entity* const entities[2] = {target->entity, parent};
    const int32_t count = parent ? 2 : 1;

    const float arriveBy = GoalFloat(goal, 0x20);
    const bool findPoint = GoalInt(goal, 0x60) != 0;
    if (!findPoint && DistanceSq(entity->position, aim) <= arriveBy * arriveBy)
        return kActorGoalDone;
    int32_t& found = ActorGoal_Param<int32_t>(goal, 0xE0);
    Vec4 point = LoadVec(goal, 0xD0);
    if (found)
    {
        if (DistanceSq(entity->position, point) <= arriveBy * arriveBy)
            return kActorGoalDone;
        if (DistanceSq(point, aim) > GoalFloat(goal, 0xE8))
            found = 0;
    }
    if (!found)
    {
        if (findPoint)
        {
            if (!entity->world->navigation.setup || !HasAgent(entity))
                return kActorGoalFailed;
            found = entityMindHuman_util_823A6678(entity, nullptr, &aim, Context(entity), GoalFloat(goal, 0x64),
                                                  GoalFloat(goal, 0x68), 0.0f, entities, count, 0, 1, &point);
            StoreVec(goal, 0xD0, point);
            if (!found)
                return kActorGoalFailed;
            const float reach = entity_strategy::Distance(aim, point) + kKeepPoint;
            ActorGoal_Param<float>(goal, 0xE8) = reach * reach;
        }
        else
        {
            ActorGoal_Param<float>(goal, 0xEC) = targetRadius;
            point = aim;
            StoreVec(goal, 0xD0, point);
        }
    }

    const bool reachable = !g_isReachableHook || g_isReachableHook(entity, &point, 1, nullptr);
    float arrive = 0.0f;
    if (reachable)
        arrive = entity_strategy::Radius(entity) + entity->scaleZ * body->reachPastRadius + GoalFloat(goal, 0xEC) + arriveBy + 0.1f;
    const bool faceOnArrival = GoalInt(goal, 0x7C) != 0;
    const float speed = GoalFloat(goal, 0xF0);
    int32_t result = kActorGoalRunning;
    if (GoalInt(goal, 0x80))
    {
        const Vec4 way = Flat(Sub(point, entity->position));
        if (Dot3(way, way) < arrive * arrive && !faceOnArrival)
            result = kActorGoalDone;
        else
            PushStick(pad, Scale(Vec3_Normalize(way), speed));
    }
    else
    {
        result = WalkByGoal(mind, goal, 0x30, &point, faceOnArrival ? 0.0f : arrive, GoalFloat(goal, 0x24), speed,
                            entities, count);
    }
    if (result != kActorGoalDone)
        return result;
    if (GoalInt(goal, 0x74) && !entityMindHuman_util_82279688(body))
        return kActorGoalRunning;
    if (!faceOnArrival)
        return kActorGoalDone;
    const Vec4 way = Flat(Sub(target->shape.base, entity->position));
    if (Dot3(way, way) > 0.0f)
        PushStick(pad, Scale(Vec3_Normalize(way), speed));
    return kActorGoalRunning;
}

// 0x82273038. The course's segments of class 6 are for flying.
int32_t entityMindHuman_Slot7_helper_82273038(Entity_AC4* mind, ActorGoal* goal)
{
    constexpr int32_t kFlyingSegment = 6;
    constexpr float kLeadTime = 0.2f;
    constexpr float kLeastLead = 2.5f;
    constexpr float kToMetres = 0.4470278f;
    Entity* const entity = mind->entity;
    EntityAC8* const body = entity->body;
    if (!mind->path)
        return kActorGoalFailed;
    WorldPathFollower* const block = mind->pathFollower;
    if (block->hasFinished)
        return kActorGoalDone;
    UsesStr_warptodestwarpiffailed(mind, goal, block);
    if (block->segment->kind == kFlyingSegment && !Flag(body, kActorBodyFlagIsFlying) &&
        !Flag(body, kActorBodyFlagIsTakingOff))
    {
        entityMindHuman_util_8227E5F8(mind, "fly");
    }
    if (GoalFloat(goal, 0x24) > 0.0f)
        entityMindHuman_Slot7_helper_8243B5E8(mind, goal, block);

    const float speed = actor_state::Length3(entity->velocity) * entity_mind::kMilesPerHour;
    const float lead =
        GoalFloat(goal, 0x1C) > 0.0f ? GoalFloat(goal, 0x1C) : std::max(speed * kLeadTime, kLeastLead);
    float limit = block->segment->endPoint->speedLimit;
    body->speedLimitScale = 1.0f;
    if (limit > 0.0f)
    {
        const float top = actor_state::TopSpeed(body);
        if (top > limit)
            limit = speed - (speed - limit) * block->segmentFraction;
        body->speedLimitScale = limit * kToMetres / top;
    }
    block->aimDistance = lead;
    Vec4 point = block->aimPoint;
    point.y += GoalFloat(goal, 0x34);
    PushSticks(entity->pad, Scale(Vec3_Normalize(Sub(point, entity->position)), GoalFloat(goal, 0x18)));
    return kActorGoalRunning;
}

// 0x8243B5E8
void entityMindHuman_Slot7_helper_8243B5E8(const Entity_AC4* mind, ActorGoal* goal, WorldPathFollower* block)
{
    const float dt = mind->entity->frameTime;
    float& across = ActorGoal_Param<float>(goal, 0x2C);
    float& up = ActorGoal_Param<float>(goal, 0x30);
    float& height = ActorGoal_Param<float>(goal, 0x34);
    float& time = ActorGoal_Param<float>(goal, 0x38);
    if (CountDown(&time, dt))
    {
        across = actor_state::Random() * GoalFloat(goal, 0x24);
        up = actor_state::Random() * GoalFloat(goal, 0x20);
        time = actor_state::Random() * 2.0f + 3.0f;
    }
    const float acrossStep = camera_modes::Clamp(across - block->levelPathBlend, -dt, dt);
    height += camera_modes::Clamp(up - height, -dt, dt);
    block->levelPathBlend += acrossStep;
}

// 0x8243B430. The block is found off the path once hasStarted is set and isOnPath clear.
void UsesStr_warptodestwarpiffailed(Entity_AC4* mind, ActorGoal* goal, WorldPathFollower* block)
{
    constexpr float kActionAfter = 1.0f;
    constexpr float kPathEnd = 0.999f;
    Entity* const entity = mind->entity;
    const float limit = GoalFloat(goal, 0x28);
    float& time = ActorGoal_Param<float>(goal, 0x3C);
    if (block->hasStarted && !block->isOnPath)
    {
        time += entity->frameTime;
        if (time <= (limit == 0.0f ? kActionAfter : limit))
            return;
        if (limit == 0.0f)
        {
            SetDestination(mind, block->aimPoint);
            entityMindHuman_util_8227E5F8(mind, "warptodestwarpiffailed");
        }
        else
        {
            WorldPathSegment* const segment = block->lastFoundSegment;
            const WorldPathPoint* const start = segment->startPoint;
            float angles[3]{};
            Vector3_ToPitchYaw(&angles[0], &angles[1], start->direction);
            Vec4 point = start->innerPoint;
            point.y = point.y - entity->capsuleBase.y * (entity->modelScale * entity->scaleZ) + 1.0f;
            Common_util_823D0C48(entity, &point, angles, nullptr, 1, 1);
            block->hasStarted = 1;
            block->aimFraction = kPathEnd;
            block->segment = segment;
            block->aimSegment = segment;
            block->distance = segment->startDistance;
            block->aimPoint = segment->endPoint->position;
        }
    }
    time = 0.0f;
}

// 0x8243B750
int32_t entityMindHuman_Slot7_helper_8243B750(Entity_AC4* mind, ActorGoal* goal)
{
    Entity* const entity = mind->entity;
    int32_t& started = ActorGoal_Param<int32_t>(goal, 0x6C);
    if (!started)
    {
        started = 1;
        if (!mind->pathFollower)
            return kActorGoalFailed;
        Vec4 start = mind->pathFollower->aimPoint;
        if (entity->world->navigation.setup && HasAgent(entity))
        {
            const Vec4 from = start;
            entityMindHuman_util_823A6678(entity, nullptr, &from, Context(entity), 5.0f, 5.0f, 0.0f, nullptr, 0, 0, 1,
                                          &start);
        }
        StoreVec(goal, 0x70, start);
    }
    const Vec4 point = LoadVec(goal, 0x70);
    const int32_t result = WalkByGoal(mind, goal, 0x30, &point, GoalFloat(goal, 0x20) + 0.1f, GoalFloat(goal, 0x24),
                                      GoalFloat(goal, 0x60));
    if (result == kActorGoalRunning && entityMindHuman_util_8224B558(mind, &point))
        return kActorGoalDone;
    return result;
}

// 0x8243B1B0
int32_t entityMindHuman_Slot7_helper_8243B1B0(Entity_AC4* mind, ActorGoal* goal)
{
    const Entity* const entity = mind->entity;
    const Entity* const vehicle = entity->targetVehicle;
    if (!vehicle)
        return kActorGoalFailed;
    if (entity->boardingVehicle == vehicle)
        return kActorGoalDone;
    const Vec4 point = vehicle->position;
    const float arrive = vehicle->modelScale * vehicle->capsuleRadius * vehicle->scaleZ + GoalFloat(goal, 0x20) + 0.1f;
    const int32_t result = WalkByGoal(mind, goal, 0x30, &point, arrive, GoalFloat(goal, 0x24), GoalFloat(goal, 0x60));
    if (result == kActorGoalRunning && entityMindHuman_util_8224B558(mind, &point))
        return kActorGoalDone;
    return result;
}

// 0x8243AC88
int32_t entityMindHuman_Slot7_helper_8243AC88(Entity_AC4* mind, ActorGoal* goal)
{
    const Entity* const entity = mind->entity;
    const EntityAC8* const body = entity->body;
    if (!CanBeSteered(body))
        return kActorGoalRunning;
    const float time = GoalFloat(goal, 0x20);
    const float speed = GoalFloat(goal, 0x24);
    const Vec4 velocity =
        Common_util_82208AE8(Vec4{}, GoalFloat(goal, 0x30), actor_state::TopSpeed(body) * speed);
    const Vec4 point = AddScaled(entity->position, velocity, time - goal->runTime);
    if (GoalInt(goal, 0x2C))
    {
        PushStick(entity->pad, velocity);
        SetStickLength(entity->pad, speed);
    }
    else if (WalkPlainly(mind, entity->pad, &point, 0.0f, 2.0f, 1) == kActorGoalRunning)
    {
        SetStickLength(entity->pad, speed);
    }
    return goal->runTime < time ? kActorGoalRunning : kActorGoalDone;
}

// 0x8243AE80. Up or down it, and on the way it leads once it's off.
int32_t entityMindHuman_Slot7_helper_8243AE80(const Entity_AC4* mind, ActorGoal* goal)
{
    const Entity* const entity = mind->entity;
    const EntityAC8* const body = entity->body;
    const bool climbs = GoalInt(goal, 0x18) != 0;
    int32_t& leadsOn = ActorGoal_Param<int32_t>(goal, 0x30);
    if (!leadsOn && body->climbPole)
    {
        const auto* const pole = static_cast<const LevelPole*>(body->climbPole);
        if (pole->continues)
            StoreVec(goal, 0x20, pole->nextPosition);
        leadsOn = pole->continues != 0;
    }
    if (Flag(body, kActorBodyFlagIsOnClimbPole))
        PushStick(entity->pad, Vec4{climbs ? 1.0f : -1.0f, 0.0f, 0.0f, 0.0f});
    else if (Flag(body, kActorBodyFlagIsOnTheFloor))
        return kActorGoalDone;
    else if (climbs && leadsOn)
        PushStick(entity->pad, Vec3_Normalize(Sub(LoadVec(goal, 0x20), entity->position)));
    return kActorGoalRunning;
}

// 0x8243B8F8. Around the other in eighths of a turn, to the point in front of it.
int32_t entityMindHuman_Slot7_helper_8243B8F8(Entity* entity, Entity* other, float gap, float near, int32_t toShape)
{
    constexpr uint32_t kShapeFlags = 0x2000;
    constexpr float kEighth = 0.78539819f;
    if (!other)
        return kActorGoalFailed;
    const Vec4 me = Flat(entity->position);
    const LevelShape* const shape =
        toShape ? LevelShapes_FindContainingOrNearest(&entity->world->levelShapes, &entity->position, kShapeFlags) : nullptr;
    Vec4 way = other->velocity;
    if (shape)
        way = Sub(shape->center, entity->position);
    else if (way.x == 0.0f && way.y == 0.0f && way.z == 0.0f)
        way = Forward(other);
    way = Vec3_Normalize(Flat(way));

    const Vec4 there = Flat(other->position);
    const float radius = WideRadius(entity) + WideRadius(other) + gap;
    const float turn = Dot3(Vec3_Cross(way, kUp), Sub(there, me)) < 0.0f ? -kEighth : kEighth;
    Vec4 points[4];
    points[0] = AddScaled(there, way, radius);
    for (int32_t i = 1; i < 4; ++i)
    {
        const float angles[3] = {0.0f, turn * static_cast<float>(i), 0.0f};
        points[i] = Add(there, Common_util_82234CA8(angles, Sub(points[0], there)));
    }
    const Vec4 normal = Vec3_Cross(Sub(there, me), turn > 0.0f ? Scale(kUp, -1.0f) : kUp);
    int32_t next = 3;
    while (next > 0 && !(Dot3(normal, Sub(points[next], me)) > 0.0f))
        --next;
    if (DistanceSq(me, points[next]) < near * near)
    {
        if (next == 0)
            return kActorGoalDone;
        --next;
    }
    PushStick(entity->pad, Vec3_Normalize(Flat(Sub(points[next], entity->position))));
    return kActorGoalRunning;
}

// 0x82439F50
int32_t entityMindHuman_Slot7_helper_82439F50(Entity_AC4* mind, const Vec4* point, const MindJumpParams* params,
                                              MindJumpState* state)
{
    constexpr float kNear = 0.35f;
    constexpr int32_t kHoldFrames = 2;
    Entity* const entity = mind->entity;
    EntityAC8* const body = entity->body;
    WorldPad* const pad = entity->pad;
    const Vec4 way = Sub(*point, entity->position);
    if (actor_state::LengthXZ(way) > kNear)
        PushStick(pad, Vec3_Normalize(Flat(way)));
    if (state->endFlag && Flag(body, state->endFlag))
        return kActorGoalDone;
    if (state->keptFlag)
        actor_state::SetFlag(body, state->keptFlag);
    const Vec4 position = entity->position;
    if (!params->mayLeaveBox)
    {
        state->boxMax[1] = std::max(state->boxMin[1], position.y) + 1.0f;
        if (!Aabb_ContainsPointMinMax(&position.x, state->boxMin, state->boxMax))
            return kActorGoalFailed;
    }

    const bool onFloor = Flag(body, kActorBodyFlagIsOnTheFloor);
    if (state->jumpCount && entityMindHuman_Slot7_helper_8243A230(params, point, &position, onFloor))
    {
        if (!onFloor && !params->countsInAir)
        {
            state->timeInBox = 0.0f;
            return kActorGoalRunning;
        }
        if (std::fabs(avatar_YawDeltaToPoint(entity, point)) > entity_mind::kHalfPi)
            PushStick(pad, Vec4{});
        if (Flag(body, kActorBodyFlagIsGrabbingLedge))
        {
            state->timeInBox = 0.0f;
            return kActorGoalRunning;
        }
        state->timeInBox += entity->frameTime;
        return state->timeInBox >= params->stayTime ? kActorGoalDone : kActorGoalRunning;
    }
    state->timeInBox = 0.0f;
    if (state->buttonFrames)
    {
        if (onFloor)
            --state->buttonFrames;
    }
    else
    {
        if (onFloor && point->y - position.y > entityMindHuman_Slot7_helper_82541258(entity))
            return kActorGoalFailed;
        state->buttonFrames = kHoldFrames;
        ++state->jumpCount;
    }
    if (state->buttonFrames)
        PadState_OrButtons(pad, kButtonJump);
    return kActorGoalRunning;
}

// 0x8243A230
bool entityMindHuman_Slot7_helper_8243A230(const MindJumpParams* params, const Vec4* point, const Vec4* position,
                                           int32_t onFloor)
{
    if (!onFloor && !params->countsInAir)
        return false;
    const float* const centre = &point->x;
    float low[3];
    float high[3];
    for (int32_t i = 0; i < 3; ++i)
    {
        low[i] = centre[i] - params->boxSize[i] * 0.5f;
        high[i] = centre[i] + params->boxSize[i] * 0.5f;
    }
    return Aabb_ContainsPointMinMax(&position->x, low, high);
}

// 0x82541258
float entityMindHuman_Slot7_helper_82541258(const Entity* entity)
{
    constexpr float kJumpHeight = 3.0f;
    const EntityAC8* const body = entity->body;
    if (!HasState(body, kStateJump) || Flag(body, kActorBodyFlagIsInVehicle))
        return -1.0f;
    const float reach = HasState(body, kStateLedgeGrab) ? entity_strategy::Height(entity) * 0.75f : 0.0f;
    return reach + kJumpHeight;
}

// 0x82438548
int32_t entityMindHuman_Slot7_helper_82438548(Entity_AC4* mind, ActorGoal* goal)
{
    Entity* const entity = mind->entity;
    const TargetBox* const box = TargetOf(entity);
    if (!box)
        return kActorGoalDone;
    const float far = GoalFloat(goal, 0x78);
    const float arrive = GoalFloat(goal, 0x2C);
    if (far < GapToBox(entity, box) + arrive)
        return kActorGoalDone;
    float& time = ActorGoal_Param<float>(goal, 0x7C);
    int32_t& found = ActorGoal_Param<int32_t>(goal, 0x80);
    int32_t& searching = ActorGoal_Param<int32_t>(goal, 0x84);
    if (found && !searching)
    {
        time -= entity->frameTime;
        if (time <= 0.0f)
        {
            time += kFindAgain;
            found = 0;
        }
    }
    if (!found)
    {
        searching = 1;
        Vec4 point;
        const int32_t result = entityMindHuman_shared_823A3638(entity, box->entity, far, GoalFloat(goal, 0x20),
                                                               ActorGoal_Param<uint32_t>(goal, 0x3C), &point);
        if (result == kActorGoalFailed)
            return result;
        if (result == kActorGoalDone)
        {
            SetDestination(mind, point);
            found = 1;
            searching = 0;
        }
    }
    if (found &&
        entityMindHuman_util_8224A3D0(mind, entity->pad, &Destination(mind), arrive, GoalFloat(goal, 0x30),
                                      GoalFloat(goal, 0x6C), nullptr, 0, ActorGoal_Param<uint32_t>(goal, 0x3C), 0,
                                      GoalFloat(goal, 0x44), GoalFloat(goal, 0x48), GoalFloat(goal, 0x4C),
                                      GoalFloat(goal, 0x50), GoalFloat(goal, 0x54), 0, 0, 0.0f, 0.0f,
                                      0.0f) == kActorGoalDone &&
        !searching)
    {
        time = 0.0f;
        found = 0;
    }
    return kActorGoalRunning;
}

// 0x82438780
int32_t entityMindHuman_Slot7_helper_82438780(Entity_AC4* mind, ActorGoal* goal)
{
    Entity* const entity = mind->entity;
    const TargetBox* const box = TargetOf(entity);
    if (!box || GoalFloat(goal, 0x70) < GapToBox(entity, box))
        return kActorGoalDone;
    float& time = ActorGoal_Param<float>(goal, 0x78);
    time -= entity->frameTime;
    if (time <= 0.0f)
    {
        time += kFindAgain;
        Vec4 found;
        if (!entityMindHuman_shared_823A3890(entity, box->entity, GoalFloat(goal, 0x20), GoalFloat(goal, 0x34), &found))
        {
            time = 0.0f;
            return kActorGoalRunning;
        }
        SetDestination(mind, found);
    }
    const Vec4 point = Destination(mind);
    entityMindHuman_Slot7_helper_823A3AE8(entity, box, &point, &ActorGoal_Param<float>(goal, 0x74));
    if (entityMindHuman_Slot7_helper_823A3FA0(mind, entity->pad, &Destination(mind)) == kActorGoalDone)
        time = 0.0f;
    return kActorGoalRunning;
}

// 0x82438930. A body that can leap out of the way does as the vehicle is about to run it over.
int32_t entityMindHuman_Slot7_helper_82438930(Entity_AC4* mind, ActorGoal* goal)
{
    static constexpr int32_t kCanLeap[] = {kActorBodyFlagIntoStand, kActorBodyFlagIsIdle, kActorBodyFlagIsStanding,
                                           kActorBodyFlagIsWalking};
    constexpr float kNever = 9999.9f;
    constexpr float kLeapTime = 0.75f;
    Entity* const entity = mind->entity;
    const Entity* const vehicle = entity->targetVehicle;
    EntityAC8* const body = entity->body;
    if (!vehicle)
        return kActorGoalDone;
    if (GoalInt(goal, 0x4C) && Flag(body, kActorBodyFlagIsWalking) && body->state != kStateWalkPanic)
        Common_util_822495A8(body, kStateWalkPanic);
    float hit = kNever;
    if (!banjoactorStrategy_util(entity, vehicle, &hit))
        return kActorGoalDone;
    float course = 0.0f;
    if (GoalInt(goal, 0x50) && hit < kLeapTime && Common_util_821DE6D8(body, kCanLeap, 4) &&
        Vector3_ToYaw(&course, vehicle->velocity))
    {
        if (!body->leapsWithoutTurning)
        {
            float side = 0.0f;
            Vector3_ToYaw(&side, Sub(entity->position, vehicle->position));
            const float angles[3] = {
                0.0f, WrapPi(side - course) >= 0.0f ? side + entity_mind::kHalfPi : side - entity_mind::kHalfPi, 0.0f};
            Common_util_82224670(entity, angles, 0);
        }
        Common_util_822495A8(body, kStateLeapOutOfWay);
        return kActorGoalDone;
    }

    float& time = ActorGoal_Param<float>(goal, 0x48);
    time -= entity->frameTime;
    if (time <= 0.0f)
    {
        time += kFindAgain;
        Vec4 found;
        if (!entityMindHuman_shared_823A3890(entity, vehicle, GoalFloat(goal, 0x40), GoalFloat(goal, 0x28), &found))
        {
            time = 0.0f;
            return kActorGoalRunning;
        }
        SetDestination(mind, found);
    }
    const Vec4 point = Destination(mind);
    entityMindHuman_Slot7_helper_823A3C00(entity, vehicle, &point, &ActorGoal_Param<float>(goal, 0x44));
    if (WalkPlainly(mind, entity->pad, &Destination(mind), 1.0f, 0.0f, ActorGoal_Param<uint32_t>(goal, 0x30)) ==
        kActorGoalDone)
    {
        time = 0.0f;
    }
    return kActorGoalRunning;
}

// 0x823A3AE8
void entityMindHuman_Slot7_helper_823A3AE8(const Entity* entity, const TargetBox* box, const Vec4* point,
                                           float* yaw)
{
    TurnAway(entity, box->shape.base, *point, yaw);
}

// 0x823A3C00
void entityMindHuman_Slot7_helper_823A3C00(const Entity* entity, const Entity* other, const Vec4* point, float* yaw)
{
    TurnAway(entity, other->position, *point, yaw);
}

// 0x823A3FA0
int32_t entityMindHuman_Slot7_helper_823A3FA0(Entity_AC4* mind, WorldPad* pad, const Vec4* point)
{
    constexpr float kArriveSq = 0.010000001f;
    const Entity* const entity = mind->entity;
    if (CanBeSteered(entity->body))
    {
        const Vec4 way = Sub(*point, entity->position);
        if (Dot3(way, way) < kArriveSq)
            return kActorGoalDone;
        PushSticks(pad, Vec3_Normalize(way));
    }
    return kActorGoalRunning;
}

// 0x82437158
int32_t entityMindHuman_Slot7_helper_82437158(Entity_AC4* mind, ActorGoal* goal)
{
    Entity* const entity = mind->entity;
    float radius = GoalFloat(goal, 0x20);
    if (radius == 0.0f)
        radius = FLT_MAX;
    float distance;
    if (TargetBox* const box = Common_util_8239E058(&entity->world->targets, entity, radius, &distance,
                                                         ActorGoal_Param<uint32_t>(goal, 0x1C),
                                                         ActorGoal_Param<uint32_t>(goal, 0x18), 0, -1, 0))
    {
        Common_util_8227E238(mind, box, 0);
        return kActorGoalDone;
    }
    float& time = ActorGoal_Param<float>(goal, 0x24);
    if (time == 0.0f || CountDown(&time, entity->frameTime))
        return kActorGoalFailed;
    return kActorGoalRunning;
}

// 0x8243AA10
int32_t entityMindHuman_Slot7_helper_8243AA10(Entity_AC4* mind, ActorGoal* goal)
{
    Entity* const entity = mind->entity;
    if (GoalInt(goal, 0x28))
    {
        SetDestination(mind, SetupPosition(entity));
        return kActorGoalDone;
    }
    const Vec4 origin = GoalInt(goal, 0x24) ? SetupPosition(entity) : entity->position;
    const float radius = mind->extraReturnRadius + GoalFloat(goal, 0x1C);
    const uint32_t mask = ActorGoal_Param<uint32_t>(goal, 0x34);
    const LevelShape* const shape = entity->targetShape;
    Vec4 point;
    int32_t found = 0;
    if (shape && GoalInt(goal, 0x30))
    {
        found = LevelShape_RandomPointInside(&entity->world->levelShapes, shape, &point);
        point.y = origin.y;
    }
    else if (HasAgent(entity))
    {
        PathEngineContext* const context = Context(entity);
        if (!shape)
            found = entityMindHuman_util_823A6080(entity, &origin, context, &point, radius, mask);
        else if (GoalInt(goal, 0x20))
            found = entityMindHuman_Slot7_helper_823A63A8(entity, shape, context, &point, mask);
        else
            found = entityMindHuman_Slot7_helper_823A64C0(entity, &origin, shape, context, &point, radius, mask);
    }
    if (!found)
        return kActorGoalFailed;
    SetDestination(mind, point);
    return kActorGoalDone;
}

// 0x8243A850
int32_t entityMindHuman_Slot7_helper_8243A850(Entity_AC4* mind, ActorGoal* goal)
{
    Entity* const entity = mind->entity;
    const bool asPlaced = GoalInt(goal, 0x24) != 0;
    if (!asPlaced && !HasAgent(entity))
        return kActorGoalFailed;
    const Vec4 origin = GoalInt(goal, 0x20) ? SetupPosition(entity) : entity->position;
    const LevelTownsfolkSpot* const marker = entityMindHuman_Slot7_helper_82514F98(
        &entity->world->level->townsfolkSpots, GoalFloat(goal, 0x18), GoalFloat(goal, 0x1C), origin);
    if (!marker)
        return kActorGoalFailed;
    const Vec4 from = marker->position;
    Vec4 point = from;
    if (!asPlaced && !entityMindHuman_util_823A6678(entity, nullptr, &from, Context(entity), -1.0f, -1.0f, 0.0f,
                                                    nullptr, 0, 0, 1, &point))
    {
        return kActorGoalFailed;
    }
    SetDestination(mind, point);
    return kActorGoalDone;
}

// 0x82514F98
const LevelTownsfolkSpot* entityMindHuman_Slot7_helper_82514F98(const TownsfolkSpots* markers,
                                                                            float least, float most, const Vec4& origin)
{
    constexpr int32_t kMarkerType = 9;
    ObjectGrid* const grid = &markers->world->objectGrid;
    MarkerSearch search{};
    search.minDistance = least;
    search.maxDistance = most;
    search.origin = origin;
    InlineArray_Init(&search.found, sizeof(const LevelTownsfolkSpot*), 1, 0);
    const int32_t slot = Common_util_82230050(grid);
    Common_util_8222BB58(grid, &origin, most, kMarkerType, entityMindHuman_Slot7_callback, slot, &search);
    grid->slotsInUse[slot] = 0;
    const LevelTownsfolkSpot* marker = nullptr;
    if (search.found.count)
    {
        const auto index =
            static_cast<uint32_t>(actor_state::Random() * static_cast<float>(search.found.count));
        marker = InlineArray_Begin<const LevelTownsfolkSpot*>(search.found)[index];
    }
    InlineArray_Free(&search.found);
    return marker;
}

// 0x82515348
int32_t entityMindHuman_Slot7_callback(void* entry, void* context)
{
    const auto* const marker =
        static_cast<const LevelTownsfolkSpot*>(static_cast<const ObjectGridEntry*>(entry)->owner);
    auto* const search = static_cast<MarkerSearch*>(context);
    const float distance = entity_strategy::Distance(search->origin, marker->position);
    if (marker->kind == search->kind && distance <= search->maxDistance && distance >= search->minDistance)
        *static_cast<const LevelTownsfolkSpot**>(InlineArray_Push(&search->found)) = marker;
    return 1;
}

// 0x8243AFE0
int32_t entityMindHuman_Slot7_helper_8243AFE0(Entity_AC4* mind, ActorGoal* goal)
{
    Entity* const entity = mind->entity;
    const Vec4 origin = GoalInt(goal, 0x1C) ? SetupPosition(entity) : entity->position;
    Entity* const vehicle = entityMindHuman_Slot7_helper_824FC028(
        entity->world->level, &origin, GoalFloat(goal, 0x18), GoalInt(goal, 0x20), GoalInt(goal, 0x24),
        GoalInt(goal, 0x28), GoalInt(goal, 0x30), GoalInt(goal, 0x34));
    if (!vehicle)
        return kActorGoalFailed;
    entity->targetVehicle = vehicle;
    return kActorGoalDone;
}

// 0x824FC028. needsAmmo and needsFuel turn down one without a whole second left on its second and first time there.
Entity* entityMindHuman_Slot7_helper_824FC028(const WorldLevel* level, const Vec4* origin, float radius,
                                              int32_t kind, int32_t placeKind, int32_t nearest, int32_t needsAmmo,
                                              int32_t needsFuel)
{
    constexpr int32_t kAnyKind = 1;
    const auto lessThanOne = [](float time) { return time > -1.0f && time < 1.0f; };
    Entity* best = nullptr;
    float bestSq = 0.0f;
    Entity* const* const end = InlineArray_End<Entity*>(level->vehicles);
    for (Entity* const* entry = InlineArray_Begin<Entity*>(level->vehicles); entry < end; ++entry)
    {
        Entity* const vehicle = *entry;
        if (kind != kAnyKind && !Vehicle_util_825F6710(vehicle, kind, 0, placeKind))
            continue;
        if (needsAmmo && lessThanOne(vehicle->resourcesLeft[1]))
            continue;
        if (needsFuel && lessThanOne(vehicle->resourcesLeft[0]))
            continue;
        const float distanceSq = DistanceSq(vehicle->position, *origin);
        if (radius != 0.0f && distanceSq > radius * radius)
            continue;
        if (!nearest)
            return vehicle;
        if (!best || distanceSq < bestSq)
        {
            best = vehicle;
            bestSq = distanceSq;
        }
    }
    return best;
}
