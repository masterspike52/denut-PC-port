#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"
#include "core/thread_context.h"
#include "game/actor_mind.h"
#include "game/asset_handlers.h"
#include "game/avatar_callouts.h"
#include "game/avatar_net_fields.h"
#include "game/avatar_net_objects.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_world_of_sport.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/multiplayer.h"
#include "game/object_grid.h"
#include "game/session.h"
#include "game/vehicle_core.h"
#include "game/vortex_action.h"

using namespace avatars_misc;

namespace
{
EntityAvatarBallState& Ball(Entity* entity)
{
    return entity->ball;
}

// Its model's radius at its scale.
float ModelRadius(const Entity* entity)
{
    return entity->modelScale * entity->sphereRadius * entity->scaleZ;
}

HavokReferencedObject* NewSphere(float radius)
{
    constexpr int32_t kSphereSize = 32;
    constexpr int32_t kShapeMemoryClass = 39;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kSphereSize, kShapeMemoryClass);
    hkpSphereShape_ctor(static_cast<HavokSphereShape*>(memory), radius);
    auto* const sphere = static_cast<HavokReferencedObject*>(memory);
    sphere->memSizeAndFlags = kSphereSize;
    return sphere;
}

HavokReferencedObject* NewTranslated(HavokReferencedObject* shape, const Vec4& translation)
{
    constexpr int32_t kTranslateShapeSize = 48;
    constexpr int32_t kShapeMemoryClass = 39;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kTranslateShapeSize, kShapeMemoryClass);
    HavokReferencedObject* const moved = hkpConvexTranslateShape_ctor(memory, shape, &translation);
    moved->memSizeAndFlags = kTranslateShapeSize;
    return moved;
}

// The body's velocity at its position (+0x110).
Vec4 VelocityAtCentre(const void* body)
{
    const Vec4 offset = Vec4_Sub(HavokEntity_Position(body), HavokEntity_CenterOfMass(body));
    return Vec4_Add(Vec3_Cross(HavokRigidBody_AngularVelocity(body), offset), HavokRigidBody_LinearVelocity(body));
}

bool IsTouched(const Entity* entity)
{
    const auto* const end = InlineArray_End<CollisionContactRecord>(entity->collisionInfo.records);
    for (const auto* record = InlineArray_Begin<CollisionContactRecord>(entity->collisionInfo.records); record < end; ++record)
    {
        const uint32_t flags = record->flags;
        if (!(flags & 0x4) && !(flags & 0x1) && (record->approachSpeed >= 0.0f || (flags & 0x50010)))
            return true;
    }
    return entity->isHeld != 0;
}

NetField* LastContactField(MultiplayerObject* net)
{
    return &static_cast<BallNetFields*>(net->fields)->lastContactId;
}
} // namespace

// 0x823F2348
void EntityAvatarBall_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarBallParams);
}

// 0x823F2360
const ObjectClass* EntityAvatarBall_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarBall_GetSize;
        table.init = EntityAvatarBall_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarBall_HandleMessage;
        table.createNetObject = EntityAvatarBallNetObj_New;
        table.step = EntityAvatarBall_Step;
        table.stepAfterPhysics = EntityAvatarBall_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x823F2400
int32_t EntityAvatarBall_Init(Object* object, const ObjCreateParams* createParams)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarBallState& own = Ball(entity);
    const auto* const params = static_cast<const EntityAvatarBallParams*>(createParams);
    own.makesNoBody = params->makesNoBody;
    own.usesModelRadius = params->usesModelRadius;
    own.radius = params->radius;
    own.angularDamping = params->angularDamping;
    own.isInObjectGrid = params->isInObjectGrid;
    own.isBodyCentred = params->isBodyCentred;
    own.wasTouched = 0;
    own.isHoverActionInWorld = 0;
    own.restLinearDamping = params->restLinearDamping;
    own.dampedSpeed = params->dampedSpeed;
    own.waterDrag = params->waterDrag;
    own.slowTime = 0.0f;
    own.hoversUntilTouched = params->hoversUntilTouched;
    own.hoverAction = nullptr;
    own.floatsAtHeight = params->floatsAtHeight;
    own.floatHeight = params->floatHeight;
    own.floatDistance = params->floatDistance;
    own.floatSpeed = params->floatSpeed;
    own.floatTime = params->floatTime;
    own.floatAction = nullptr;
    if (g_isOnline)
        entity->collisionFlags |= 8;
    return 1;
}

// 0x823F24A0
void EntityAvatarBall_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarBallState& own = Ball(entity);
    if (own.hoversUntilTouched && IsTouched(entity))
        own.wasTouched = 1;
    if (entity->targetBox)
    {
        TargetShape shape = entity->targetBox->shape;
        shape.base = entity->position;
        shape.base.y -= own.radius;
        TargetBox_SetShape(entity->targetBox, &shape, &entity->velocity);
    }
    avatar_Step(entity, world);
}

// 0x823F2590
void EntityAvatarBall_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    constexpr float kSettleTime = 2.0f;
    EntityAvatarBallState& own = Ball(entity);
    const float time = Entity_GetUnpausedFrameTime(entity);
    void* const body = entity->rigidBody;
    if (own.waterDrag > 0.0f && EntityAvatarBall_IsInWater(entity))
    {
        if (body)
        {
            const Vec4 force = Vec4_Scaled(VelocityAtCentre(body), -(entity->mass * own.waterDrag));
            const Vec4 centre = HavokEntity_Position(body);
            hkpEntity_Activate(body);
            HavokMotion_ApplyPointForce(HavokEntity_Motion(body), std::max(entity->frameTime, 0.01f), &force, &centre);
        }
    }
    else if (own.restLinearDamping > 0.0f && body)
    {
        const float speed = Vec4_Length3(VelocityAtCentre(body));
        float value = 0.0f;
        if (speed < 0.01f || own.dampedSpeed <= 0.0f || speed >= own.dampedSpeed)
        {
            own.slowTime = 0.0f;
        }
        else
        {
            own.slowTime += time;
            if (own.slowTime > kSettleTime)
                value = Math_Remap(speed, 0.0f, own.dampedSpeed, own.restLinearDamping, 0.0f);
        }
        HavokRigidBody_SetDamping(body, value, HavokRigidBody_AngularDamping(body));
    }

    if (!own.hoversUntilTouched && own.hoverAction)
        EntityAvatarBall_DetachBasketballHoop(entity);
    if (own.wasTouched)
    {
        if (vehicle_core::IsLocal(entity))
        {
            entity->hasNewTarget = 0;
            entity->stopsActuator = 1;
            entity->holdsTarget = 0;
            own.wasTouched = 0;
            own.hoversUntilTouched = 0;
        }
    }
    else if (own.hoversUntilTouched)
    {
        entity->stopsActuator = 1;
        entity->holdsTarget = 0;
        entity->hasNewTarget = 1;
        entity->targetLinearDamping = 0.5f;
        entity->movesToTarget = 1;
        entity->targetLinearSmoothing = 0.0f;
        entity->turnsToTarget = 1;
        entity->targetLinearPeriod = 0.8f;
        entity->targetAngularDamping = 0.5f;
        entity->targetTorqueSmoothing = 0.0f;
        entity->targetAngularPeriod = 0.8f;
        entity->targetPosition = own.startPosition;
        entity->targetRotation = own.startRotation;
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x823F2880
void EntityAvatarBall_HandleMessage(Object* object, void* message)
{
    constexpr int32_t kCalloutCollected = 237;
    constexpr uint8_t kPlayers = 8;
    Entity* const entity = AsEntity(object);
    EntityAvatarBallState& own = Ball(entity);
    MultiplayerObject* const net = entity->netObject;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
        EntityAvatarBall_CreatePhysicsBody(entity);
        break;
    case kObjMsgAvatarSceneInsertHavok:
        if (own.floatsAtHeight)
            EntityAvatarBall_CreateBodyAction(entity);
        HavokRigidBody_SetDamping(entity->rigidBody, HavokRigidBody_LinearDamping(entity->rigidBody),
                                  own.angularDamping);
        break;
    case kObjMsgSceneAvatarInserted:
    {
        avatar_HandleMessage(object, message);
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object != entity)
            return;
        if (!own.usesModelRadius)
            Entity_SetScale(entity, own.radius / ModelRadius(entity), 0);
        TargetShape shape;
        Entity_GetTargetShape(entity, &shape);
        if (own.isInObjectGrid)
            TargetBox_Create(&entity->world->targets, entity, 4, 0, 1, &shape, 1, 1);
        return;
    }
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object != entity)
            break;
        EntityAvatarBall_DetachBasketballHoop(entity);
        if (own.floatAction)
        {
            WorldPhysics_RemoveAction(&entity->world->physics, own.floatAction);
            HavokReferencedObject_RemoveReference(own.floatAction);
            own.floatAction = nullptr;
        }
        if (entity->shape)
            HavokReferencedObject_RemoveReference(static_cast<HavokReferencedObject*>(entity->shape));
        break;
    case kObjMsgSceneBegin:
        if (own.hoversUntilTouched)
            EntityAvatarBall_AttachBasketballHoop(entity);
        break;
    case kObjMsgBanjoChallengeCollectedObject:
        Entity_RunCallouts(entity, kCalloutCollected, nullptr);
        break;
    case kObjMsgBanjoChallengeMultiPlayerResetObject:
        if (net)
        {
            const auto* const own = static_cast<const AvatarNetObj*>(net);
            AvatarNetObj_WarpEntity(net, net->linkedObject, &own->netPosition, &own->netRotation);
            if (NetObj_IsLocal(net))
                NetObj_WriteStateBits(net, false, false, false, false);
        }
        break;
    case kObjMsgBanjoChallengeMultiPlayerGetLastContactID:
        if (net)
        {
            const uint8_t player = static_cast<uint8_t>(LastContactField(net)->GetLocalValue());
            if (player < kPlayers)
            {
                auto* const contact = static_cast<WorldMessageLastContactID*>(message);
                contact->player = Session_FindPlayerByValue(player);
                contact->isAnswered = 1;
            }
        }
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x823F2B50
void EntityAvatarBall_CreatePhysicsBody(Entity* entity)
{
    constexpr uint32_t kFilterBody = 2;
    constexpr Vec4 kNoRotation = {0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
    EntityAvatarBallState& own = Ball(entity);
    own.startPosition = entity->position;
    own.startRotation = entity->rotation;
    if (own.makesNoBody)
        return;
    if (own.usesModelRadius)
        own.radius = ModelRadius(entity);

    HavokReferencedObject* shape = NewSphere(own.radius);
    HavokMassProperties mass{};
    hkpInertiaTensorComputer_computeSphere(own.radius, entity->mass, &mass);
    Vec4 centre{};
    if (!own.isBodyCentred)
    {
        const Vec4 up = {0.0f, own.radius, 0.0f, 0.0f};
        HavokReferencedObject* const moved = NewTranslated(shape, up);
        HavokReferencedObject_RemoveReference(shape);
        shape = moved;
        entity->centerOfMassOffset = Vec4_Add(up, entity->centerOfMassOffset);
        centre = entity->centerOfMassOffset;
    }
    mass.centerOfMass = centre;
    HavokReferencedObject* const body = RigidBody_CreateDynamic(shape, entity, kFilterBody, &mass, entity->friction,
                                                                entity->restitution, centre, kNoRotation);
    HavokRigidBody_SetDamping(body, HavokRigidBody_LinearDamping(body), own.angularDamping);
    entity->shape = shape;
    entity->rigidBody = body;
}

// 0x823F2DA0
void EntityAvatarBall_CreateBodyAction(Entity* entity)
{
    EntityAvatarBallState& own = Ball(entity);
    if (own.floatAction || !entity->rigidBody)
        return;
    own.floatAction = HavokActionFloatAtHeight_New(entity->rigidBody, own.floatHeight, own.floatDistance, own.floatSpeed, 1.0f / own.floatTime);
    AddAction(&entity->world->physics, own.floatAction);
}

// 0x823F2E98. The action never goes into the world, so it does nothing to the ball.
void EntityAvatarBall_AttachBasketballHoop(Entity* entity)
{
    EntityAvatarBallState& own = Ball(entity);
    if (own.isHoverActionInWorld)
        return;
    own.hoverAction = BasketballHoopAction_New();
    hkpArrayAction_AddEntity(own.hoverAction, entity->rigidBody);
    own.isHoverActionInWorld = 1;
}

// 0x823F2F68
void EntityAvatarBall_DetachBasketballHoop(Entity* entity)
{
    EntityAvatarBallState& own = Ball(entity);
    if (!own.isHoverActionInWorld)
        return;
    WorldPhysics_RemoveAction(&entity->world->physics, own.hoverAction);
    hkpArrayAction_RemoveEntity(own.hoverAction, entity->rigidBody);
    HavokReferencedObject_RemoveReference(own.hoverAction);
    own.isHoverActionInWorld = 0;
}

// 0x823F2FF8
bool EntityAvatarBall_IsInWater(const Entity* entity)
{
    if (entity->isPartlySubmerged || entity->isProbeInWater)
        return true;
    const float radius = ModelRadius(entity);
    const float bottom = entity->position.y - radius;
    LevelWater* const water = entity->world->water;
    float height;
    return water && LevelWater_GetHeight(water, &entity->position.x, &height, nullptr, 0) &&
           height > radius * 0.4f + bottom;
}
