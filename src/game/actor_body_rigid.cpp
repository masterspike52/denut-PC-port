#include "game/actor_body_rigid.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

#include "core/caff.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "core/thread_context.h"
#include "game/actor_body.h"
#include "game/actor_body_ride.h"
#include "game/actor_body_physics.h"
#include "game/actuator.h"
#include "game/asset_handlers.h"
#include "game/avatar_callouts.h"
#include "game/collision_info.h"
#include "game/gruntbot_constraint.h"
#include "game/level_script.h"
#include "game/mouse_spring.h"
#include "game/specospy_action.h"
#include "game/state_common.h"
#include "game/vehicle_flight.h"
#include "game/worlds.h"

using namespace actor_state;

float g_avoidanceSettings[11]; // 0x82DE81E4

namespace
{
constexpr int32_t kShapeMemoryClass = 39;
constexpr int32_t kActionMemoryClass = 41;
constexpr int32_t kSphereSize = 32;
constexpr int32_t kTranslateShapeSize = 48;
constexpr int32_t kListShapeSize = 112;
constexpr uint8_t kMotionFixed = 7;      // an hkpMotion's type
constexpr uint8_t kMotionCharacter = 9;      // likewise
constexpr uint32_t kFilterModelShape = 20;
constexpr uint32_t kFilterSphere = 9;
constexpr uint32_t kFilterBody = 2;
constexpr uint32_t kFilterBodyHeld = 29; // while the script's isReplay is set
constexpr int32_t kCalloutHardContact = 158;
constexpr Vec4 kZero{0.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kIdentityRotation{0.0f, 0.0f, 0.0f, 1.0f};

// objMsgId_Banjo_Scene_Vehicle_BreakUp and objMsgId_Banjo_Scene_Vehicle_Merge, whose vehicles these are.
struct VehiclesMessage : WorldMessage
{
    Entity* vehicle;    // 0x04
    Entity* mergedInto; // 0x08
    Entity* newVehicle; // 0x0C
};

template <typename T>
void Release(T*& object)
{
    if (object)
    {
        HavokReferencedObject_RemoveReference(object);
        object = nullptr;
    }
}

HavokReferencedObject* NewSphere(float radius)
{
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kSphereSize, kShapeMemoryClass);
    hkpSphereShape_ctor(static_cast<HavokSphereShape*>(memory), radius);
    auto* const sphere = static_cast<HavokReferencedObject*>(memory);
    sphere->memSizeAndFlags = kSphereSize;
    return sphere;
}

// Adds the action to this thread's world, unless the block still has it queued to go: then it just stays.
void AddAction(WorldPhysics* block, void* action)
{
    for (void** queued = InlineArray_Begin<void*>(block->actionsToRemove); queued < InlineArray_End<void*>(block->actionsToRemove);
         ++queued)
    {
        if (*queued == action)
        {
            InlineArray_Remove(&block->actionsToRemove, queued);
            return;
        }
    }
    hkpWorld_AddAction(t_threadContext.world, action);
}

// Its followedEntity goes by the vehicle constraint now holds, if it still does.
void FollowHeld(ActorRigidMover* own)
{
    if ((own->constraint.constraint || own->constraint.needsRemake) && own->constraint.target)
    {
        own->followedEntity = own->constraint.target;
        return;
    }
    own->followedEntity = nullptr;
    own->followPoint = kZero;
}
} // namespace

HavokActionAngularDashpot::HavokActionAngularDashpot(void* body) : HavokUnaryAction(body, 0)
{
    targetRotation = kIdentityRotation;
    strength = 0.1f;
    damping = 0.01f;
    unk40 = kZero;
    isActive = 1;
    name = "Angular Dashpot (ACTIVE)";
}

void HavokActionAngularDashpot::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kActionMemoryClass);
}

// 0x82335528
bool Quat_HasTurnAxis(const Vec4& rotation)
{
    return Length3(rotation) > 0x1p-23f;
}

// 0x823355D0
void HavokActionAngularDashpot::ApplyAction(const HavokStepInfo* step)
{
    if (!isActive)
        return;
    const float scale = step->deltaTime * 200.0f;
    const Vec4 turn = Quat_Multiply(HavokRigidBody_Rotation(entity),
                                    Vec4{-targetRotation.x, -targetRotation.y, -targetRotation.z, targetRotation.w});
    Vec4 axis = kZero;
    if (Quat_HasTurnAxis(turn))
        axis = Quat_GetShortestTurnAxis(turn);
    float angle = Math_AcosClamped(std::fabs(turn.w)) * 2.0f;
    if (angle > kPi)
    {
        angle -= kPi;
        axis = Vec4{-axis.x, -axis.y, -axis.z, axis.w};
    }
    const Vec4 spin = HavokRigidBody_AngularVelocity(entity);
    const float turning = angle * (strength * scale);
    const float slowing = damping * scale;
    const Vec4 impulse{-(axis.x * turning + spin.x * slowing), -(axis.y * turning + spin.y * slowing),
                       -(axis.z * turning + spin.z * slowing), -(axis.w * turning + spin.w * slowing)};
    HavokRigidBody_ApplyAngularImpulse(entity, &impulse);
}

// 0x82279A68
void actorBody_CreateMover(ActorBody* body, const ActorBodyParams* params)
{
    if (body->physicsKind != 1)
        return;
    auto* const own = static_cast<ActorRigidMover*>(Mem_AllocZeroed(sizeof(ActorRigidMover)));
    body->mover = own;
    own->deathState = 89;
    own->action = nullptr;
    own->actionHoldCount = 0;
    own->deletesAction = 0;
    own->isAtRest = 0;
    own->turnDamping = params->turnDamping;
    own->turnStrength = params->turnStrength;
    own->rotationDashpot = nullptr;
    own->hasGoalRotation = 0;
    own->goalRotation = kIdentityRotation;
    own->springStrength = params->springStrength;
    own->positionSpring = nullptr;
    own->hasGoalPosition = 0;
    own->goalPosition = kZero;
    own->avoidPush = kZero;
    own->avoidsObstacles = 0;
    std::memcpy(g_avoidanceSettings, params->avoidanceSettings, sizeof(g_avoidanceSettings));
    actorBody_InitSphere(body, params);
    own->impactCalloutChance = 1.0f;
    body->entity->isActorBody = 1;
    body->entity->collisionFlags |= 0x10;
    SetFlag(body, kActorBodyFlagCanBeFlipped);
    body->entity->neverHolds = 1;
}

// 0x8227A020
void actorBody_InitSphere(ActorBody* body, const ActorBodyParams* params)
{
    ActorRigidMover* const own = body->mover;
    const float scale = body->entity->scaleZ;
    own->hasSphere = params->hasSphere;
    if (!params->hasSphere)
    {
        own->sphereRadius = 0.0f;
        own->sphereCentre = kZero;
        return;
    }
    own->sphereRadius = params->sphereRadius * scale;
    own->sphereCentre = Vec4{params->sphereCentre[0] * scale, params->sphereCentre[1] * scale, params->sphereCentre[2] * scale, 0.0f};
    actorBody_CreateRigidBody(body);
}

// 0x8227A0D8
void actorBody_CreateRigidBody(ActorBody* body)
{
    Entity* const entity = body->entity;
    ActorRigidMover* const own = body->mover;
    HavokAsset* const asset = entity->havokAsset;
    if (!asset || !(entity->bodyFlags & 8))
        return;

    own->modelShape = HavokAsset_GetScaledShape(asset, Vec4{entity->scaleX, entity->scaleY, entity->scaleZ, entity->scaleW});
    HavokMassProperties mass{};
    entity->havokAssetKind = asset->loaderKind;
    if (asset->loaderKind == 1 || asset->loaderKind == 4)
    {
        if (asset->loaderKind == 1)
            HavokShapesChunk_GetMassProperties(HavokAsset_FindShapesChunk(asset), &mass, entity->mass);
        else
            HavokPackfileChunk_GetMassProperties(HavokAsset_FindPackfileChunk(asset), &mass, entity->mass);
        mass.centerOfMass.x += entity->centerOfMassOffset.x;
        mass.centerOfMass.y += entity->centerOfMassOffset.y;
        mass.centerOfMass.z += entity->centerOfMassOffset.z;
        mass.centerOfMass.w += entity->centerOfMassOffset.w;
    }

    HavokReferencedObject* sphere = NewSphere(own->sphereRadius);
    void* const moved = hkThreadMemory_allocateChunk(t_havokThreadMemory, kTranslateShapeSize, kShapeMemoryClass);
    own->sphereShape = hkpConvexTranslateShape_ctor(moved, sphere, &own->sphereCentre);
    own->sphereShape->memSizeAndFlags = kTranslateShapeSize;
    Release(sphere);

    HavokReferencedObject* const shapes[2] = {own->modelShape, own->sphereShape};
    void* const list = hkThreadMemory_allocateChunk(t_havokThreadMemory, kListShapeSize, kShapeMemoryClass);
    own->listShape = hkpListShape_ctor(list, shapes, 2);
    own->listShape->memSizeAndFlags = kListShapeSize;
    hkpListShape_setCollisionFilterInfo(static_cast<HavokListShape*>(own->listShape), 0, kFilterModelShape);
    hkpListShape_setCollisionFilterInfo(static_cast<HavokListShape*>(own->listShape), 1, kFilterSphere);

    const LevelScript* const script = Level_CurrentScript();
    const uint32_t filter = script && script->isReplay ? kFilterBodyHeld : kFilterBody;
    entity->rigidBody = RigidBody_CreateDynamic(own->listShape, entity, filter, &mass, entity->friction, entity->restitution,
                                             entity->transform.r[3], Quat_Normalize(Quat_FromMatrix(entity->transform)));
    entity->shape = own->listShape;
}

// 0x8227A640
void actorBody_ReleaseRigidBody(ActorBody* body)
{
    Entity* const entity = body->entity;
    ActorRigidMover* const own = body->mover;
    if (entity->rigidBody && HavokEntity_MotionType(entity->rigidBody) != kMotionCharacter)
        hkReferencedObject_removeReference(entity->rigidBody);
    entity->rigidBody = nullptr;
    Release(own->listShape);
    Release(own->modelShape);
    Release(own->sphereShape);
}

// 0x822D6608
HavokReferencedObject* HavokAsset_GetScaledShape(const HavokAsset* asset, const Vec4& scale)
{
    auto* const shape = reinterpret_cast<HavokReferencedObject*>(Caff_Pointer(asset->mainObject));
    if (!shape || HavokShape_Type(shape) != kShapeSphere)
        return shape;
    // Havok's identity transform.
    const Matrix44 identity{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {}}};
    Vec4 aabb[2];
    HavokShape_GetAabb(shape, &identity, 0.0f, aabb);
    return NewSphere(std::max(std::max(scale.x, scale.y), scale.z) * aabb[1].x);
}

// 0x82260968
void actorBody_HandleMoverMessage(ActorBody* body, void* message)
{
    ActorRigidMover* const own = body->mover;
    Entity* const entity = body->entity;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarMoveToPosition:
        actorBody_HandleRideMessage(body, message);
        break;
    case kObjMsgAvatarSceneInsertHavok:
        hkpEntity_Activate(entity->rigidBody);
        break;
    case kObjMsgSceneAvatarInserted:
        GruntbotConstraint_HandleMessage(&own->constraint, message);
        actorBody_HandleSpecospyMessage(entity->body, message);
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const auto* const removed = static_cast<const WorldMessageAvatarInserted*>(message);
        GruntbotConstraint_HandleMessage(&own->constraint, message);
        if (removed->object == entity)
        {
            GameWorld* const world = entity->world;
            actorBody_ReleaseStabiliserMouseSpring(body, world);
            actorBody_ReleaseStabiliserAngularDashpot(body, world);
        }
        actorBody_HandleSpecospyMessage(body, message);
        if (removed->object == entity && own->action)
        {
            if (HavokAction_World(own->action))
                WorldPhysics_RemoveAction(&removed->world->physics, own->action);
            Release(own->action);
        }
        if (own->followedEntity == removed->object)
        {
            own->followedEntity = nullptr;
            own->followPoint = kZero;
        }
        break;
    }
    case kObjMsgSceneRigidBodyRemoved:
        GruntbotConstraint_HandleMessage(&own->constraint, message);
        break;
    case kObjMsgBanjoSceneVehicleBreakUp:
    {
        const auto* const split = static_cast<const VehiclesMessage*>(message);
        const Entity* const followed = own->followedEntity;
        GruntbotConstraint_HandleMessage(&own->constraint, message);
        if (split->newVehicle == followed || split->vehicle == followed)
            FollowHeld(own);
        break;
    }
    case kObjMsgBanjoSceneVehicleMerge:
    {
        const auto* const merge = static_cast<const VehiclesMessage*>(message);
        const Entity* const followed = own->followedEntity;
        GruntbotConstraint_HandleMessage(&own->constraint, message);
        if (merge->mergedInto == followed || merge->vehicle == followed)
            FollowHeld(own);
        break;
    }
    default:
        break;
    }
}

// 0x8227A750
void actorBody_HandleSpecospyMessage(ActorBody* body, void* message)
{
    Entity* const entity = body->entity;
    const auto* const scene = static_cast<const WorldMessageAvatarInserted*>(message);
    if (scene->type == kObjMsgSceneAvatarInserted)
    {
        if (scene->object == entity && entity->rigidBody && HavokEntity_World(entity->rigidBody) &&
            HavokEntity_MotionType(entity->rigidBody) != kMotionFixed)
            actorBody_CreateSpecospyAction(body, scene->world);
    }
    else if (scene->type == kObjMsgSceneAvatarRemoved && scene->object == entity)
    {
        ActorRigidMover* const own = body->mover;
        if (own->specospyAction)
        {
            WorldPhysics_RemoveAction(&entity->world->physics, own->specospyAction);
            Release(own->specospyAction);
        }
    }
}

// 0x8227A830
void actorBody_CreateSpecospyAction(ActorBody* body, GameWorld* world)
{
    ActorRigidMover* const own = body->mover;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(SpecospyAction), kActionMemoryClass);
    own->specospyAction = new (memory) SpecospyAction(body->entity->rigidBody, world);
    own->specospyAction->memSizeAndFlags = sizeof(SpecospyAction);
    SpecospyParams_InitDefaults(own->specospyParams);
    AddAction(&world->physics, own->specospyAction);
    own->specospyAction->isFlying = 0;
    own->specospyAction->name = "Specospy (inactive)";
}

// 0x8227A8F0
void actorBody_PlayImpactCallout(ActorBody* body)
{
    ActorRigidMover* const own = body->mover;
    Entity* const entity = body->entity;
    if (!own->playsImpactCallout)
        return;
    if (own->impactCalloutDelay != 0.0f)
        own->impactCalloutDelay = CountDown(own->impactCalloutDelay, entity->frameTime);
    if (!(own->impactCalloutDelay <= 0.0f))
        return;
    const auto* contact = InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts);
    const auto* const last = InlineArray_End<CollisionContactRecord>(entity->collisionInfo.records);
    for (const auto* record = InlineArray_Begin<CollisionContactRecord>(entity->collisionInfo.records); record < last;
         ++record, ++contact)
    {
        if ((record->flags & 4) || !(contact->impulse >= 2.0f))
            continue;
        if (Random() <= own->impactCalloutChance)
        {
            own->impactCalloutChance *= 0.92f;
            Entity_RunCallouts(entity, kCalloutHardContact, nullptr);
            own->impactCalloutDelay = 0.4f;
        }
    }
}

// 0x8227AA38
void actorBody_CreateStabiliserMouseSpring(ActorBody* body, GameWorld* world)
{
    ActorRigidMover* const own = body->mover;
    void* const memory =
        hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(HavokActionMouseSpring), kActionMemoryClass);
    own->positionSpring = new (memory) HavokActionMouseSpring(body->entity->rigidBody);
    own->positionSpring->memSizeAndFlags = sizeof(HavokActionMouseSpring);
    own->positionSpring->name = "Stabiliser MouseSpring";
    AddAction(&world->physics, own->positionSpring);
}

// 0x8227AAE0
void actorBody_CreateStabiliserAngularDashpot(ActorBody* body, GameWorld* world)
{
    ActorRigidMover* const own = body->mover;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(HavokActionAngularDashpot), kActionMemoryClass);
    own->rotationDashpot = new (memory) HavokActionAngularDashpot(body->entity->rigidBody);
    own->rotationDashpot->memSizeAndFlags = sizeof(HavokActionAngularDashpot);
    own->rotationDashpot->name = "Stabiliser AngularDashpot";
    AddAction(&world->physics, own->rotationDashpot);
}

// 0x8227ABE8
void actorBody_ReleaseStabiliserMouseSpring(ActorBody* body, GameWorld* world)
{
    ActorRigidMover* const own = body->mover;
    if (!own->positionSpring)
        return;
    WorldPhysics_RemoveAction(&world->physics, own->positionSpring);
    Release(own->positionSpring);
}

// 0x8227AC68
void actorBody_ReleaseStabiliserAngularDashpot(ActorBody* body, GameWorld* world)
{
    ActorRigidMover* const own = body->mover;
    if (!own->rotationDashpot)
        return;
    WorldPhysics_RemoveAction(&world->physics, own->rotationDashpot);
    Release(own->rotationDashpot);
}
