#include "game/avatars_incidental.h"

#include <algorithm>

#include "core/inline_array.h"
#include "core/math.h"
#include "core/memory.h"
#include "game/avatars_misc_util.h"
#include "game/camera.h"
#include "game/level_elements.h"
#include "game/object_grid.h"
#include "game/random_points.h"
#include "game/render_passes.h"
#include "game/scene_control_common.h"
#include "game/script_conditions.h"

using namespace avatars_misc;

namespace
{
using Butterfly = Entity_AC0IncidentalButterfly::Butterfly;
using SwarmMember = Entity_AC0IncidentalSwarm::Member;

constexpr float kDegrees = 0.017453292f;
constexpr float kPi = 3.1415927f;
constexpr float kHalfPi = 1.5707964f;
constexpr float kTwoPi = 6.2831855f;
constexpr uint32_t kStayInShape = 0x40; // a level shape's flag
constexpr Vec4 kZero = {0.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kUnitZ = {0.0f, 0.0f, 1.0f, 0.0f};

// The place in the world of the node the target is.
void TargetPosition(const ButterflyTarget& target, Vec4* out)
{
    Common_util_821EE470(target.node, &target.entity->transform, nutty_acres::Bones(target.entity), out);
}

// A point within the radius of the centre, or only of its upper half.
Vec4 PointAround(const Vec4& centre, float radius, bool above)
{
    const float distance = scene_control::Random() * radius;
    const float yaw = scene_control::Random() * kTwoPi;
    const float turn = scene_control::Random();
    const float pitch = above ? turn * kHalfPi : turn * kPi - kHalfPi;
    return Vec4_Add(cameraModeGame_util_8221EEB8(kZero, pitch, yaw, distance), centre);
}

// The frame of something of the size, turned and placed.
Matrix44 Frame(const Vec4& size, const Vec4& rotation, const Vec4& position)
{
    Matrix44 frame =
        Matrix44_Multiply(Matrix44_Scaling(size.x, size.y, size.z), Matrix44_RotationQuaternion(rotation));
    frame.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
    return frame;
}
} // namespace

// 0x82403F90
const ObjectClass* EntityAvatarIncidentalButterfly_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarIncidentalButterfly_GetSize;
        table.init = EntityAvatarIncidentalButterfly_Init;
        table.destroy = EntityAvatarIncidentalButterfly_Destroy;
        table.handleMessage = EntityAvatarIncidentalButterfly_HandleMessage;
        table.step = EntityAvatarIncidentalButterfly_Slot5;
        table.addToDrawList = EntityAvatarIncidentalButterfly_Slot12;
        return table;
    }();
    return &objectClass;
}

// 0x82403F78. The Xbox's own entity is 2784 bytes.
void EntityAvatarIncidentalButterfly_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarIncidentalButterflyParams);
}

// 0x82404020
int32_t EntityAvatarIncidentalButterfly_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0IncidentalButterfly& own = entity->incidentalButterfly;
    const auto& own1C0 = *static_cast<const EntityAvatarIncidentalButterflyParams*>(params);
    const float scale = entity->modelScale * entity->scaleZ;
    if (own1C0.butterflyCount < 1)
        return 0;
    own.butterflyCount = own1C0.butterflyCount;
    own.turnShare = own1C0.turnShare;
    own.minTurnSpeed = own1C0.turnSpeedRange[0] * kDegrees;
    own.maxTurnSpeed = own1C0.turnSpeedRange[1] * kDegrees;
    own.butterflies = static_cast<Butterfly*>(Mem_AllocZeroed(static_cast<uint32_t>(own.butterflyCount * sizeof(Butterfly))));
    for (Butterfly* butterfly = own.butterflies; butterfly < own.butterflies + own.butterflyCount; ++butterfly)
    {
        butterfly->size = scene_control::RandomBetween(own1C0.sizeRange[0], own1C0.sizeRange[1]) * scale;
        butterfly->stepDistance = scene_control::RandomBetween(own1C0.stepRange[0], own1C0.stepRange[1]);
        butterfly->targetInterval = own1C0.retargetInterval;
        butterfly->targetIntervalVariation = own1C0.retargetVariation;
        butterfly->timeSinceTarget = own1C0.retargetInterval;
    }
    return 1;
}

// 0x82404198
void EntityAvatarIncidentalButterfly_Destroy(Object* object)
{
    Entity_AC0IncidentalButterfly& own = AsEntity(object)->incidentalButterfly;
    if (own.butterflies)
    {
        Mem_Free(own.butterflies);
        own.butterflies = nullptr;
    }
}

// 0x824041D8
void EntityAvatarIncidentalButterfly_Slot5(Entity* entity, GameWorld* world)
{
    const Entity_AC0IncidentalButterfly& own = entity->incidentalButterfly;
    const float step = entity->frameTime;
    for (int32_t i = 0; i < own.butterflyCount; ++i)
    {
        Butterfly* const butterfly = &own.butterflies[i];
        butterfly->timeSinceTarget += step;
        if (butterfly->timeSinceTarget > butterfly->targetInterval)
        {
            butterfly->timeSinceTarget -=
                scene_control::RandomBetween(-butterfly->targetIntervalVariation, butterfly->targetIntervalVariation) + butterfly->targetInterval;
            EntityAvatarIncidentalButterfly_PickRandomTargetPoint(entity, &butterfly->targetPosition);
        }
        EntityAvatarIncidentalButterfly_SteerButterfly(entity, butterfly);
    }
    avatar_Slot5(entity, world);
}

// 0x824042D8
void EntityAvatarIncidentalButterfly_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0IncidentalButterfly& own = entity->incidentalButterfly;
    avatar_HandleMessage(object, message);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgAvatarSceneInsert)
    {
        entity->queryMask = 0;
    }
    else if (type == kObjMsgSceneBegin)
    {
        const Vec4 position = entity->position;
        own.levelShape = Common_util_82206B70(&entity->world->levelShapes, &position, kStayInShape, 0);
        for (int32_t i = 0; i < own.butterflyCount; ++i)
        {
            EntityAvatarIncidentalButterfly_PickRandomTargetPoint(entity, &own.butterflies[i].position);
            EntityAvatarIncidentalButterfly_PickRandomTargetPoint(entity, &own.butterflies[i].targetPosition);
        }
    }
}

// 0x82404390. Without a model the Xbox writes through a null draw entry.
WorldDrawEntry* EntityAvatarIncidentalButterfly_Slot12(Entity* entity, void* const* localPlayers,
                                                                    WorldDrawList* list)
{
    const Entity_AC0IncidentalButterfly& own = entity->incidentalButterfly;
    if (!entity->model)
        return nullptr;
    for (int32_t i = 0; i < own.butterflyCount; ++i)
    {
        const Butterfly& butterfly = own.butterflies[i];
        const Vec4 size = {butterfly.size, butterfly.size, butterfly.size, 0.0f};
        *Common_util_82219FD8(entity, localPlayers, list)->frames =
            Frame(size, Quat_Normalize(Quat_FromEuler(butterfly.angles)), butterfly.position);
    }
    return nullptr;
}

// 0x82404A60
void EntityAvatarIncidentalButterfly_PickRandomTargetPoint(Entity* entity, Vec4* target)
{
    constexpr uint32_t kFirstTargets = 3;
    const LevelShape* const shape = entity->incidentalButterfly.levelShape;
    if (!shape)
        return;
    Array* targets = Array_Create(sizeof(ButterflyTarget), kFirstTargets);
    ObjectGrid_QueryLevelShape(entity->world, shape, 0, EntityAvatarIncidentalButterfly_CollectTargetNodes,
                               &targets);
    EntityAvatarIncidentalButterfly_shared_helper(&targets, shape);
    if (const uint32_t count = Array_Count(targets))
    {
        const auto index = static_cast<int32_t>(scene_control::Random() * static_cast<float>(count));
        TargetPosition(reinterpret_cast<const ButterflyTarget*>(targets->begin)[index], target);
    }
    Mem_Free(targets);
}

// 0x82404BA0
void EntityAvatarIncidentalButterfly_shared_helper(Array** targets, const LevelShape* shape)
{
    Array* inside = Array_Create(sizeof(ButterflyTarget), Array_Count(*targets));
    const auto* const end = reinterpret_cast<const ButterflyTarget*>((*targets)->end);
    for (const auto* target = reinterpret_cast<const ButterflyTarget*>((*targets)->begin); target < end; ++target)
    {
        Vec4 position;
        TargetPosition(*target, &position);
        if (LevelShape_ContainsPoint(&position, shape))
            *static_cast<ButterflyTarget*>(Array_Push(&inside)) = *target;
    }
    Mem_Free(*targets);
    *targets = inside;
}

// 0x82404C80
int32_t EntityAvatarIncidentalButterfly_CollectTargetNodes(void* entry, void* context)
{
    constexpr uint16_t kTargetNode = 23;
    const Entity* const entity = static_cast<const Entity*>(static_cast<const ObjectGridEntry*>(entry)->owner);
    const EntityAudioPoint10* node = nullptr;
    while (avatar_FindNextModelNodeById(entity, &node, kTargetNode))
        *static_cast<ButterflyTarget*>(Array_Push(static_cast<Array**>(context))) = ButterflyTarget{node, entity};
    return 1;
}

// 0x82404D70
void EntityAvatarIncidentalButterfly_SteerButterfly(Entity* entity,
                                                    Entity_AC0IncidentalButterfly::Butterfly* butterfly)
{
    const Entity_AC0IncidentalButterfly& own = entity->incidentalButterfly;
    const float step = entity->frameTime;
    Vec4 toTarget = Vec4_Sub(butterfly->targetPosition, butterfly->position);
    if (Vec4_Length3(toTarget) < butterfly->stepDistance)
    {
        EntityAvatarIncidentalButterfly_PickRandomTargetPoint(entity, &butterfly->targetPosition);
        toTarget = Vec4_Sub(butterfly->targetPosition, butterfly->position);
    }
    float pitch;
    float yaw;
    Vector3_ToPitchYaw(&pitch, &yaw, toTarget);
    butterfly->angles[0] =
        Common_util_82210520(butterfly->angles[0], pitch, own.minTurnSpeed, own.maxTurnSpeed, own.turnShare, step);
    butterfly->angles[1] = Common_util_82210520(butterfly->angles[1], yaw, own.minTurnSpeed, own.maxTurnSpeed, own.turnShare, step);
    const Vec4 heading = Vec3_Normalize(Common_util_82234CA8(butterfly->angles, kUnitZ));
    butterfly->position = Vec4_AddScaled(butterfly->position, heading, butterfly->stepDistance);
}

// 0x82404F08
const ObjectClass* EntityAvatarIncidentalSwarm_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarIncidentalSwarm_GetSize;
        table.init = EntityAvatarIncidentalSwarm_Init;
        table.destroy = EntityAvatarIncidentalSwarm_Destroy;
        table.handleMessage = EntityAvatarIncidentalSwarm_HandleMessage;
        table.step = EntityAvatarIncidentalSwarm_Slot5;
        table.addToDrawList = EntityAvatarIncidentalSwarm_Slot12;
        return table;
    }();
    return &objectClass;
}

// 0x82404EF0. The Xbox's own entity is 2848 bytes.
void EntityAvatarIncidentalSwarm_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarIncidentalSwarmParams);
}

// 0x82404F98
int32_t EntityAvatarIncidentalSwarm_Init(Object* object, const ObjCreateParams* params)
{
    constexpr uint32_t kFirstPoints = 10;
    constexpr uint32_t kGraphWorldAmbient = 0x80000000;
    Entity* const entity = AsEntity(object);
    Entity_AC0IncidentalSwarm& own = entity->incidentalSwarm;
    const auto& own1C0 = *static_cast<const EntityAvatarIncidentalSwarmParams*>(params);
    const float scale = entity->modelScale * entity->scaleZ;
    if (own1C0.memberCount < 1)
        return 0;
    own.memberCount = own1C0.memberCount;
    own.swarmRadius = own1C0.swarmRadius;
    own.minTurnSpeed = own1C0.turnSpeedRange[0] * kDegrees;
    own.maxTurnSpeed = own1C0.turnSpeedRange[1] * kDegrees;
    own.turnShare = own1C0.turnShare;
    own.centreInterval = own1C0.centreMoveInterval;
    own.centreTimeLeft = own1C0.centreMoveInterval;
    own.centreIntervalVariation = own1C0.centreMoveVariation;
    own.centre = entity->position;
    own.greatestDistance = own1C0.swarmRadius;
    own.unk58 = own1C0.unk1F0 * own1C0.unk1F0;
    own.isHidden = 0;
    InlineArray_Init(&own.centrePoints, sizeof(Vec4), kFirstPoints, 0);
    own.members = static_cast<SwarmMember*>(Mem_AllocZeroed(static_cast<uint32_t>(own.memberCount * sizeof(SwarmMember))));
    for (SwarmMember* member = own.members; member < own.members + own.memberCount; ++member)
    {
        member->position = PointAround(own.centre, own.swarmRadius, own.staysAboveCentre != 0);
        member->targetPosition = PointAround(own.centre, own.swarmRadius, own.staysAboveCentre != 0);
        const float size = scene_control::RandomBetween(own1C0.sizeRange[0], own1C0.sizeRange[1]) * scale;
        member->size = Vec4{size, size, size, size};
        member->stepDistance = scene_control::RandomBetween(own1C0.stepRange[0], own1C0.stepRange[1]);
    }
    if (ModelInstance* const model = Model(entity))
        model->renderGraph->flags |= kGraphWorldAmbient;
    return 1;
}

// 0x82405328
void EntityAvatarIncidentalSwarm_Destroy(Object* object)
{
    Entity_AC0IncidentalSwarm& own = AsEntity(object)->incidentalSwarm;
    InlineArray_Free(&own.centrePoints);
    if (own.members)
    {
        Mem_Free(own.members);
        own.members = nullptr;
    }
}

// 0x82405370
void EntityAvatarIncidentalSwarm_Slot5(Entity* entity, GameWorld* world)
{
    constexpr float kArrivedSteps = 10.0f;
    Entity_AC0IncidentalSwarm& own = entity->incidentalSwarm;
    const float step = entity->frameTime;
    if (own.isHidden)
        return;
    own.centreTimeLeft -= step;
    if (own.centreTimeLeft < 0.0f)
    {
        own.centreTimeLeft += scene_control::RandomBetween(-own.centreIntervalVariation, own.centreIntervalVariation) + own.centreInterval;
        if (own.levelShape && own.centrePoints.count)
        {
            const auto index = static_cast<int32_t>(scene_control::Random() * static_cast<float>(own.centrePoints.count));
            own.centre = InlineArray_Begin<Vec4>(own.centrePoints)[index];
        }
        else if (own.levelShape)
        {
            LevelShape_RandomPointInside(&world->levelShapes, own.levelShape, &own.centre);
        }
    }

    Vec4 middle = kZero;
    for (int32_t i = 0; i < own.memberCount; ++i)
    {
        SwarmMember& member = own.members[i];
        float angles[3];
        QuaternionToAngles(member.rotation, angles);
        Vec4 toTarget = Vec4_Sub(member.targetPosition, member.position);
        if (Vec4_Length3(toTarget) < member.stepDistance * kArrivedSteps)
        {
            if (own.staysAboveCentre)
                Random_PointInHemisphere(&member.targetPosition, &own.centre, own.swarmRadius);
            else
                Random_PointInSphere(&member.targetPosition, &own.centre, own.swarmRadius);
            toTarget = Vec4_Sub(member.targetPosition, member.position);
        }
        float pitch;
        float yaw;
        Vector3_ToPitchYaw(&pitch, &yaw, toTarget);
        angles[0] = Common_util_82210520(angles[0], pitch, own.minTurnSpeed, own.maxTurnSpeed, own.turnShare, step);
        angles[1] = Common_util_82210520(angles[1], yaw, own.minTurnSpeed, own.maxTurnSpeed, own.turnShare, step);
        const Vec4 heading = Vec3_Normalize(Vector3_RotateByEuler(angles, kUnitZ));
        member.position = Vec4_AddScaled(member.position, heading, member.stepDistance);
        middle = Vec4_Add(middle, member.position);
        member.rotation = Quat_Normalize(Quat_FromEuler(angles));
    }
    middle = Vec4_Scaled(middle, 1.0f / static_cast<float>(own.memberCount));
    for (int32_t i = 0; i < own.memberCount; ++i)
        own.greatestDistance = std::max(own.greatestDistance, Vec4_Distance3(own.members[i].position, middle));
    entity->sphereRadius = own.greatestDistance;
    avatar_Slot5(entity, world);

    if (Common_util_82217A50(entity))
        entity->translation = Vec4_Through(middle, entity->attachment->inverseParentFrame);
    else
        entity->translation = middle;
    entity->hasTransform = 0;
    entity->wantedPosition = entity->translation;
    Common_util_82217AC8(entity);
}

// 0x82405D48
void EntityAvatarIncidentalSwarm_HandleMessage(Object* object, void* message)
{
    constexpr uint16_t kPointElement = 1;
    Entity* const entity = AsEntity(object);
    Entity_AC0IncidentalSwarm& own = entity->incidentalSwarm;
    avatar_HandleMessage(object, message);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgAvatarSceneInsert)
    {
        entity->queryMask = 0;
    }
    else if (type == kObjMsgSceneBegin)
    {
        const GameWorld* const world = entity->world;
        own.levelShape = Common_util_82206B70(&world->levelShapes, &own.centre, kStayInShape, 0);
        if (!own.levelShape)
            return;
        const LevelElementLists* const elements = world->elementLists;
        for (uint16_t id = LevelElements_FindIdByType(elements, kPointElement, true, 0, false); id;
             id = LevelElements_FindNextIdByType(elements, id, kPointElement, true, 0))
        {
            Vec4 position;
            Common_util_823936E0(elements, id, &position);
            if (LevelShape_ContainsPoint(&position, own.levelShape))
                *static_cast<Vec4*>(InlineArray_Push(&own.centrePoints)) = position;
        }
    }
}

// 0x82405E28
WorldDrawEntry* EntityAvatarIncidentalSwarm_Slot12(Entity* entity, void* const* localPlayers,
                                                                WorldDrawList* list)
{
    constexpr float kMostDistance = 100.0f;
    Entity_AC0IncidentalSwarm& own = entity->incidentalSwarm;
    const Vec4 eye = g_currentCamera ? g_currentCamera->position : kZero;
    const Vec4 centre = entity->position;
    uint8_t plane = 0;
    if (Vec4_Distance3(eye, centre) >= kMostDistance ||
        !EntityAvatarIncidentalSwarm_util_82A03C98(&g_cameraFrustum, &centre, own.greatestDistance, &plane))
    {
        own.isHidden = 1;
        return nullptr;
    }
    WorldDrawEntry* entry = nullptr;
    for (int32_t i = 0; i < own.memberCount; ++i)
    {
        const SwarmMember& member = own.members[i];
        entry = Common_util_82219FD8(entity, localPlayers, list);
        *entry->frames = Frame(member.size, member.rotation, member.position);
    }
    own.isHidden = 0;
    return entry;
}
