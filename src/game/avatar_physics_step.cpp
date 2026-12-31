#include "game/avatar_physics.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <new>

#include "core/caff.h"
#include "core/inline_array.h"
#include "core/system_clock.h"
#include "core/thread_context.h"
#include "game/actuator.h"
#include "game/anim_layers.h"
#include "game/asset_handlers.h"
#include "game/avatar.h"
#include "game/avatar_net_object.h"
#include "game/collision_attach.h"
#include "game/collision_info.h"
#include "game/collision_listener.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/player_camera.h"
#include "game/rope_ends.h"
#include "game/script_conditions.h"
#include "game/vehicle_core.h"
#include "game/vehicle_spawn.h"
#include "game/water_query.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"

namespace
{
constexpr uint8_t kMotionKeyframed = 6; // an hkpMotion's type
constexpr uint8_t kMotionFixed = 7;     // likewise
constexpr uint8_t kMotionCharacter = 9;     // likewise
constexpr const char* kActuatorDisabled = "Actuator (disabled)";
constexpr uint32_t kPhantomLayers = 164;
constexpr uint32_t kPhantomFilterInfo = 16; // what hkpGroupFilter_SetLayer16Collisions gives on the Xbox
constexpr uint32_t kListenerOwn = 1;        // of collisionFlags
constexpr uint32_t kListenerOff = 4;        // likewise
constexpr uint32_t kInfoTouchesUnmovable = 0x40;      // of a collision info's flags
constexpr int kModelSizeSlot = 5;           // ModelChunks 0x14

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float Length3(const Vec4& v)
{
    return std::sqrt(Dot3(v, v));
}

Vec4 XYZ(const Vec4& v)
{
    return Vec4{v.x, v.y, v.z, 0.0f};
}

bool Unmovable(const void* body)
{
    const uint8_t type = HavokEntity_MotionType(body);
    return type == kMotionFixed || type == kMotionKeyframed;
}

const HavokCdBody* Root(const HavokCdBody* body)
{
    while (const HavokCdBody* const parent = HavokCdBody_Parent(body))
        body = parent;
    return body;
}

Actuator* EntityActuator(const Entity* entity)
{
    return static_cast<Actuator*>(entity->actuator);
}

// The probe a probeAction runs, or null.
RigidBodyProbe* ActionProbe(HavokReferencedObject* action)
{
    return action ? static_cast<HavokActionRigidBodyPhysics*>(action)->probe : nullptr;
}

void SetFilterInfo(void* world, void* body, uint32_t info)
{
    HavokEntity_SetFilterInfo(body, info);
    hkpWorld_UpdateCollisionFilterOnEntity(world, body, 0, 1);
}

// Takes the entity's riderPhantom out of the world and lets it go.
void DropPhantom(Entity* entity)
{
    WorldPhysics_RemovePhantom(&entity->world->physics, entity->riderPhantom, 1);
    hkReferencedObject_removeReference(entity->riderPhantom);
    entity->riderPhantom = nullptr;
    entity->avoidsRider = 0;
}

void TurnOff(Actuator* actuator, int32_t cancelsGravity)
{
    actuator->isActive = 0;
    actuator->cancelsGravityWhenOff = cancelsGravity;
    actuator->name = kActuatorDisabled;
}

// How much of it is in water, by its probe.
void TakeProbeWater(HavokReferencedObject* action, float& submergedVolume, float& unk61C, float& unk620, int32_t& isInWater,
                    int32_t& isPartlySubmerged)
{
    if (!action)
        return;
    const RigidBodyProbe* const probe = ActionProbe(action);
    submergedVolume = probe ? probe->underwaterVolume : 0.0f;
    isInWater = probe ? probe->waterFlags & 1 : 0;
    isPartlySubmerged = probe ? (probe->waterFlags >> 1) & 1 : 0;
    if (!probe)
    {
        unk61C = 0.0f;
        return;
    }
    unk620 = probe->totalVolume > 0.0f ? probe->unk104 / probe->totalVolume : 0.0f;
    unk61C = probe->unk104;
}

// vtable 0x821109CC: whether anything but the body is overlapped. With ignoresUnmovable the bodies that
// can't move don't count.
class OtherBodyPairCollector final : public HavokCdBodyPairCollector
{
public:
    void AddCdBodyPair(const HavokCdBody* body, const HavokCdBody* other) override;

    const HavokCdBody* hitRoot = nullptr;      // 0x08, the root of the body tested
    uint32_t hitShapeKey = 0;                  // 0x0C, its shape key
    const HavokCdBody* otherHitRoot = nullptr; // 0x10, the root it overlapped
    uint32_t otherHitShapeKey = 0;             // 0x14, its shape key
    void* testedBody = nullptr;                // 0x18, the body
    int32_t ignoresUnmovable = 0;              // 0x1C
};

// 0x822AC870
void OtherBodyPairCollector::AddCdBodyPair(const HavokCdBody* body, const HavokCdBody* other)
{
    const HavokCdBody* const bodyRoot = Root(body);
    const HavokCdBody* const otherRoot = Root(other);
    const void* const entity = HavokCollidable_Entity(bodyRoot);
    const void* const otherEntity = HavokCollidable_Entity(otherRoot);
    const auto counts = [this](const void* hit) { return hit != testedBody && !(ignoresUnmovable && Unmovable(hit)); };
    if (!entity && !otherEntity)
        return;
    if ((entity && !counts(entity)) || (otherEntity && !counts(otherEntity)))
        return;
    hitRoot = bodyRoot;
    hitShapeKey = HavokCdBody_ShapeKey(body);
    otherHitRoot = otherRoot;
    otherHitShapeKey = HavokCdBody_ShapeKey(other);
    endsEarly = 1;
}
} // namespace

// 0x82217398
void avatar_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    if (void* const body = entity->rigidBody)
    {
        HavokEntity_SetFrictionAndRestitution(
            body, HavokEntity_Friction(body),
            entity->restitutionOverride != FLT_MAX ? entity->restitutionOverride : entity->restitution);
        if (entity->takesCenterOfMass)
        {
            Vec4 centre = entity->centerOfMass;
            if (entity->shiftsCenterOfMass)
                centre = Vec4{centre.x + entity->centerOfMassShift.x, centre.y + entity->centerOfMassShift.y, centre.z + entity->centerOfMassShift.z,
                              centre.w + entity->centerOfMassShift.w};
            hkpRigidBody_setCenterOfMassLocal(body, &centre);
            entity->takesCenterOfMass = 0;
        }
    }
    avatar_SyncWithBody(entity, world);
    avatar_UpdateProbeWater(entity);
    avatar_UpdateSwingsAndContacts(entity);
    avatar_UpdateMovingParts(entity);
    if (entity->isHeldByActuator)
    {
        const Vec4 rotation = HavokRigidBody_Rotation(entity->rigidBody);
        ActuatorHold_Step(&entity->actuatorHold, EntityActuator(entity), entity->rigidBody, entity, &rotation);
    }
    avatar_StepActuator(entity);
    avatar_UpdateRagdollPoses(entity);
    if (const Entity* const parent = Entity_GetParent(entity))
        entity->velocity = parent->velocity;
    if (auto* const net = dynamic_cast<AvatarNetObj*>(entity->netObject); net && net->wakesBody && net->linkedObject)
    {
        if (void* const body = reinterpret_cast<Entity*>(net->linkedObject)->rigidBody)
        {
            hkpEntity_Activate(body);
            net->wakesBody = 0;
        }
    }
    avatar_UpdateGhost(entity);
}

// 0x822177E0. Its body goes where the entity was put or its parent has it; otherwise the entity follows the body.
void avatar_SyncWithBody(Entity* entity, GameWorld* world)
{
    constexpr uint32_t kPlaced = 4;
    constexpr uint32_t kActive = 0x80;
    avatar_UpdateCollisionFilter(entity);
    avatar_UpdateKeyframedMotion(entity);
    void* const body = entity->rigidBody;
    if (entity->setsMotionType)
    {
        entity->setsMotionType = 0;
        hkpRigidBody_SetMotionType(static_cast<HavokRigidBody*>(body), entity->newMotionType, 1, 0);
    }
    if (body && HavokEntity_World(body))
    {
        if (Entity_GetParent(entity))
            Entity_UpdateTransform(entity);
        if ((entity->bodyFlags & kPlaced) || Entity_GetParent(entity))
        {
            const Vec4 rotation = entity->rotation;
            const Vec4 position = entity->position;
            if (!Entity_GetParent(entity))
            {
                if (entity->isHeldByActuator)
                    Actuator_Disable(&entity->actuatorHold, entity, body, EntityActuator(entity));
                struct MovedMessage : WorldMessage // objMsgId_Scene_MoveToPositionHavok
                {
                    Entity* entity;
                } message{};
                WorldMessage_Init(&message, kObjMsgSceneMoveToPositionHavok);
                message.entity = entity;
                World_SendToObjects(world, &message);
            }
            hkpRigidBody_setPositionAndRotation(body, &position, &rotation);
            if (!Unmovable(body))
                HavokRigidBody_SetVelocities(body, entity->velocity, entity->angularVelocity);
        }
        else if (HavokEntity_MotionType(body) != kMotionCharacter)
        {
            Matrix44 transform{};
            hkpMotion_approxTransformAt(HavokEntity_Motion(body), hkpWorld_GetCurrentTime(HavokEntity_World(body)), &transform);
            Vec4 rotation{};
            hkQuaternion_setFromRotation(&rotation, &transform);
            Entity_SetPositionAndRotation(entity, transform.r[3], rotation);
            entity->velocity = HavokRigidBody_LinearVelocity(body);
            entity->angularVelocity = HavokRigidBody_AngularVelocity(body);
        }
        if (hkpEntity_IsActive(body))
            entity->bodyFlags |= kActive;
        else
            entity->bodyFlags &= ~kActive;
    }
    entity->bodyFlags &= ~kPlaced;
    avatar_UpdateRejectedBodies(entity);
}

// 0x822ACA40
void avatar_UpdateCollisionFilter(Entity* entity)
{
    constexpr uint32_t kHeldInfo = 17;
    void* const body = entity->rigidBody;
    if (!body)
        return;
    const uint32_t info = HavokEntity_FilterInfo(body);
    if (entity->collidesCount)
    {
        if (info != kHeldInfo)
            return;
        HavokEntity_SetFilterInfo(body, entity->savedFilterInfo);
        if (void* const world = HavokEntity_World(body))
        {
            hkpWorld_UpdateCollisionFilterOnEntity(world, body, 0, 1);
            hkpEntity_Activate(body);
        }
        return;
    }
    if (info == kHeldInfo)
        return;
    entity->savedFilterInfo = info;
    HavokEntity_SetFilterInfo(body, kHeldInfo);
    if (void* const world = HavokEntity_World(body))
    {
        hkpWorld_UpdateCollisionFilterOnEntity(world, body, 0, 1);
        if (HavokEntity_MotionType(body) != kMotionFixed)
            hkpEntity_Deactivate(body);
    }
}

// 0x822ACBD8
void avatar_UpdateRejectedBodies(Entity* entity)
{
    CollisionInfoListener* const listener = entity->collisionInfo.listener;
    if (!entity->avoidsRider || !entity->world || !listener || !entity->rigidBody)
        return;
    hkpGroupFilter_SetLayer16Collisions(&entity->world->physics, kPhantomLayers);
    Vec4 aabb[2]{};
    avatar_GetWorldAabb(entity, &aabb[0], &aabb[1]);
    hkpAabbPhantom_SetAabb(entity->riderPhantom, aabb);
    std::erase_if(listener->moreRejected, [entity](const void* body) {
        const int32_t count = HavokPhantom_OverlapCount(entity->riderPhantom);
        for (int32_t i = 0; i < count; ++i)
        {
            if (HavokCollidable_Entity(Root(HavokPhantom_OverlapCollidable(entity->riderPhantom, i))) == body)
                return false;
        }
        return true;
    });
    if (listener->moreRejected.empty())
        DropPhantom(entity);
}

// 0x82217618
void avatar_RejectTouchingBodies(Entity* entity)
{
    constexpr uint32_t kNoPhantom = 0x400;
    constexpr int32_t kPhantomSize = sizeof(HavokAabbPhantom); // 208 on the Xbox
    constexpr int32_t kPhantomMemoryClass = 49;
    void* const body = entity->rigidBody;
    CollisionInfoListener* const listener = entity->collisionInfo.listener;
    if ((entity->bodyFlags & kNoPhantom) || !g_isOnline || !entity->world || !body || !listener)
        return;
    if (entity->avoidsRider)
        DropPhantom(entity);

    WorldPhysics* const block = &entity->world->physics;
    Vec4 aabb[2]{};
    avatar_GetWorldAabb(entity, &aabb[0], &aabb[1]);
    entity->avoidsRider = 1;
    hkpGroupFilter_SetLayer16Collisions(block, kPhantomLayers);
    void* const memory =
        hkThreadMemory_allocateChunk(t_havokThreadMemory, kPhantomSize, kPhantomMemoryClass);
    auto* const phantom = new (memory) HavokAabbPhantom(aabb, kPhantomFilterInfo);
    phantom->memSizeAndFlags = kPhantomSize;
    entity->riderPhantom = phantom;
    HavokWorldObject_SetUserData(phantom, entity);
    WorldPhysics_AddPhantom(block, phantom, 1);
    for (int32_t i = 0; i < HavokPhantom_OverlapCount(phantom); ++i)
    {
        void* const other = HavokCollidable_Entity(Root(HavokPhantom_OverlapCollidable(phantom, i)));
        if (other && other != body && !Unmovable(other))
            CollisionInfoListener_AddUnique(listener, other);
    }
}

// 0x822169B8. The probe takes its water from the enclosed area group the entity is in.
void avatar_UpdateProbeWater(Entity* entity)
{
    constexpr float kFar = 10000.0f;
    constexpr uint16_t kInWater = 1;
    ProbeWaterCallback height = nullptr;
    ProbeAirCallback other = nullptr;
    if (entity->area)
    {
        const InlineArray& groups = entity->world->enclosedAreaSurfaces;
        for (const auto* it = InlineArray_Begin<EnclosedAreaSurface>(groups);
             it < InlineArray_End<EnclosedAreaSurface>(groups); ++it)
        {
            if (it->surfaceKind == entity->area->surfaceKind)
            {
                height = reinterpret_cast<ProbeWaterCallback>(it->waterCallback);
                other = reinterpret_cast<ProbeAirCallback>(it->airCallback);
                break;
            }
        }
    }
    RigidBodyProbe* const probe = ActionProbe(entity->probeAction);
    if (probe)
    {
        probe->waterCallback = height ? height : RigidBodyProbe_DefaultGetWaterHeight;
        probe->airCallback = other ? other : RigidBodyProbe_DefaultGetAir;
    }
    avatar_TakeProbeWater(entity);
    if (!entity->probeAction || (probe && !probe->isEnabled))
        return;

    entity->waterContacts.count = 0;
    entity->waterContacts.end = entity->waterContacts.data;
    float least = kFar;
    if (probe)
    {
        for (const auto* it = InlineArray_Begin<RigidBodyProbeEntry>(probe->shapeEntries);
             it < InlineArray_End<RigidBodyProbeEntry>(probe->shapeEntries); ++it)
        {
            auto* const record = static_cast<WaterContact*>(InlineArray_Push(&entity->waterContacts));
            if (!record)
                continue;
            const ProbeSphere& point = it->spheres[0];
            record->blockId = static_cast<uint16_t>(it->id);
            record->flags = it->waterFlags;
            record->radius = point.radius;
            record->waterHeight = point.waterHeight;
            record->depth = point.waterHeight - point.worldCentre.y;
            record->position = point.worldCentre;
            if (record->flags & kInWater)
                least = std::min(least, record->depth);
        }
        std::memcpy(entity->probeIdFlags, probe->waterFlagsById, sizeof(entity->probeIdFlags));
    }
    entity->leastWaterDepth = least == kFar ? 0.0f : least;
}

// 0x82216908
void avatar_TakeProbeWater(Entity* entity)
{
    TakeProbeWater(entity->probeAction, entity->submergedVolume, entity->probeShareVolume, entity->probeVolumeShare, entity->isProbeInWater, entity->isPartlySubmerged);
}

void avatar_TakeProbeWater(MovingPart* entry)
{
    TakeProbeWater(entry->probe.probeAction, entry->submergedVolume, entry->probeShareVolume, entry->probeVolumeShare, entry->isInWater, entry->isPartlySubmerged);
}

// 0x822A06B0
void avatar_UpdateSwingsAndContacts(Entity* entity)
{
    constexpr int32_t kUnsupported = 1; // what hkpConstraintUtils_GetConstraintPivots gives for a kind without pivots
    constexpr int32_t kLimitedHinge = 2;  // the constraint data's type
    for (auto* it = InlineArray_Begin<EntitySwing>(entity->swings); it < InlineArray_End<EntitySwing>(entity->swings);
         ++it)
    {
        void* const bodyA = HavokConstraint_Entity(it->constraint, 0);
        void* const bodyB = HavokConstraint_Entity(it->constraint, 1);
        Vec4 pivotA{};
        Vec4 pivotB{};
        if (hkpConstraintUtils_GetConstraintPivots(it->constraint, &pivotA, &pivotB) == kUnsupported)
        {
            it->position = HavokRigidBody_GetCurrentPosition(bodyA);
        }
        else
        {
            Matrix44 transform{};
            hkVector4_setTransformedPos(&it->position, HavokRigidBody_GetCurrentTransform(&transform, bodyA), &pivotA);
        }
        void* const data = HavokConstraint_Data(it->constraint);
        if (HavokConstraintData_Type(data) == kLimitedHinge)
        {
            if (const float* const results =
                    HavokConstraint_Results(static_cast<HavokReferencedObject*>(it->constraint)))
                it->angle = -results[5];
            HavokLimitedHinge_GetAngleLimits(data, &it->minAngle, &it->maxAngle);
        }
        it->relativeSpin = Sub(HavokRigidBody_AngularVelocity(bodyA), HavokRigidBody_AngularVelocity(bodyB));
    }

    const uint32_t flags = entity->collisionFlags;
    if (!(flags & kListenerOwn) || (flags & kListenerOff))
        return;
    CollisionInfo* const info = &entity->collisionInfo;
    void* const rejected = Caff_Pointer(entity->rejectedBody);
    bool hit = false;
    if (entity->rigidBody && HavokEntity_World(entity->rigidBody))
    {
        CollisionInfo_CollectContacts(info, entity->rigidBody, nullptr, flags);
        info->listener->rejected = rejected;
        hit = (info->flags & kInfoTouchesUnmovable) != 0;
    }
    for (auto* it = InlineArray_Begin<EntityBodyListener>(entity->bodyListeners); it < InlineArray_End<EntityBodyListener>(entity->bodyListeners);
         ++it)
    {
        CollisionInfo_CollectContacts(info, it->body, it->listener, flags);
        it->listener->rejected = rejected;
        if (info->flags & kInfoTouchesUnmovable)
            hit = true;
    }
    if (hit)
        info->flags |= kInfoTouchesUnmovable;
    else
        info->flags &= ~kInfoTouchesUnmovable;
}

// 0x822171C8
void avatar_UpdateMovingParts(Entity* entity)
{
    constexpr uint32_t kAttachmentPlaced = 0x80000000;
    const int32_t buffer = entity->world->bufferIndex;
    for (const EntityBodyPart* it = entity->bodyParts; it < entity->bodyPartsEnd; ++it)
    {
        auto* const attachment = const_cast<ModelInstanceAttachment*>(it->attachment);
        if (!attachment || !(attachment->flags & kAttachmentPlaced))
            continue;
        attachment->addedLows[buffer] = Vec4{FLT_MAX, FLT_MAX, FLT_MAX, 0.0f};
        attachment->addedHighs[buffer] = Vec4{-FLT_MAX, -FLT_MAX, -FLT_MAX, 0.0f};
    }
    if (entity->followsModelRadius)
    {
        const auto* const model = reinterpret_cast<const ModelInstance*>(entity->model);
        const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
        entity->sphereRadius = static_cast<const float*>(chunks->chunks[kModelSizeSlot])[4];
    }
    const LevelScript* const script = Level_CurrentScript();
    const int32_t replaying = script ? script->isReplay : 0;
    for (MovingPart* part = entity->movingParts; part < entity->movingPartsEnd; ++part)
        MovingPart_StepAfterPhysics(part, entity->world, replaying);
}

// 0x82348A98. The bone follows the entry's body, or spareBody while that is out of the world.
void MovingPart_StepAfterPhysics(MovingPart* entry, GameWorld* world, int32_t replaying)
{
    const bool place = !(replaying && entry->isReplayed);
    void* const body = entry->body;
    const auto follow = [&](void* source) {
        const Matrix44 scale = Matrix44_Scaling(entry->scale.x, entry->scale.y, entry->scale.z);
        entry->boneFrame = Matrix44_Multiply(Matrix44_Multiply(scale, HavokRigidBody_GetTransformNow(source)), entry->offsetMatrix);
    };
    const auto placeBone = [&] {
        if (place)
            EntityBones_SetMatrix(static_cast<EntityBones*>(entry->boneSets[world->frameIndex]),
                                 static_cast<int32_t>(entry->bone), entry->boneFrame);
    };

    if (entry->worldState == 1)
    {
        if (!HavokEntity_World(body))
        {
            MovingPart_OnBodyRemoved(entry, world);
            return;
        }
        follow(body);
        entry->velocity = XYZ(HavokRigidBody_LinearVelocity(body));
        entry->angularVelocity = XYZ(HavokRigidBody_AngularVelocity(body));
        placeBone();
        avatar_TakeProbeWater(entry);
        if (entry->actuatorHold.isHeld)
        {
            const Vec4 rotation = Quat_Normalize(Quat_FromMatrix(entry->boneFrame));
            ActuatorHold_Step(&entry->actuatorHold, static_cast<Actuator*>(entry->actuator), body, entry->entity, &rotation);
        }
        CollisionInfo_CollectContacts(&entry->collisionInfo, body, nullptr, 0);
    }
    else if (entry->worldState == 0)
    {
        if (HavokEntity_World(body))
        {
            MovingPart_OnBodyAdded(entry, world);
            return;
        }
        if (entry->spareBody && HavokEntity_World(entry->spareBody))
        {
            follow(entry->spareBody);
            placeBone();
        }
    }

    if (entry->attachment && !entry->keepsBoxOnce && place)
    {
        Vec4 min = entry->attachment->initialLow;
        Vec4 max = entry->attachment->initialHigh;
        if (HavokEntity_World(body))
            HavokEntity_GetBox(body, &min, &max);
        ModelAttachment_GrowBounds(entry->attachment, world->bufferIndex, min, max);
    }
    else if (Entity* const entity = entry->entity; entity && entity->followsModelRadius && HavokEntity_World(body))
    {
        const Vec4 centre = HavokRigidBody_GetCurrentPosition(body);
        Vec4 min{};
        Vec4 max{};
        HavokEntity_GetBox(body, &min, &max);
        const float reach = Length3(Sub(centre, max)) + Length3(Sub(entity->position, centre));
        entity->sphereRadius = std::max(entity->sphereRadius * entity->scaleZ * entity->modelScale, reach);
    }
    entry->keepsBoxOnce = 0;
}

// 0x823494D8
void MovingPart_OnBodyAdded(MovingPart* entry, GameWorld* world)
{
    constexpr uint32_t kPropertyBreakablePart = 0x2001;
    CollisionInfo_AttachToBody(&entry->collisionInfo, entry->body, world, 3, 2, 2, 0, 0);
    if (!hkpEntity_GetNumConstraints(entry->body))
    {
        Entity_MakeProbe(entry, entry->body, entry->sinks != 0, entry->probeDragLevel);
        Entity_StartProbe(entry, entry->body);
    }
    if (HavokEntity_HasProperty(entry->body, kPropertyBreakablePart))
        MovingPart_LeaveObstacleSet(entry);
    entry->mass = hkpRigidBody_getMass(HavokEntity_Motion(entry->body));
    HavokRigidBody_GetShapeBox(entry->body, &entry->boxMin, &entry->boxMax);
    entry->worldState = 1;
}

// 0x82213BE8
void ActuatorHold_Step(ActuatorHold* hold, Actuator* actuator, void* body, Entity* entity, const Vec4* rotation)
{
    constexpr float kStill = 0.02f;
    constexpr float kStillTime = 0.3f;
    if (!hold->isHeld)
        return;
    if (hold->timeLeft != 0.0f)
    {
        hold->timeLeft = std::max(hold->timeLeft - entity->frameTime, 0.0f);
        if (hold->timeLeft == 0.0f)
        {
            if (actuator)
                Actuator_Disable(hold, entity, body, actuator);
            return;
        }
    }
    if (!actuator || !actuator->isActive)
        return;
    if (Quat_IsNearlySame(*rotation, hold->targetRotation))
    {
        if (!hold->hasSecondTurn)
        {
            constexpr Vec4 kZero{}; // unk_82E1B950
            hkpRigidBody_setAngularVelocity(body, &kZero);
            Actuator_Disable(hold, entity, body, actuator);
            return;
        }
        hold->hasSecondTurn = 0;
        hold->targetRotation = hold->secondTargetRotation;
        Actuator_SetTurnTarget(actuator, hold->secondTargetRotation);
    }

    const Vec4 axis = Vec3_Normalize(Quat_Rotate(*rotation, XYZ(hold->turnAxis)));
    const float off = std::fabs(Quat_GetTwistAngle(*rotation, axis) - hold->targetAngle);
    if (off < hold->lastAngleOff - kStill || off > hold->lastAngleOff + kStill)
    {
        hold->stillTime = 0.0f;
        hold->lastAngleOff = off;
    }
    else
    {
        hold->stillTime += entity->frameTime;
        if (hold->stillTime > kStillTime)
            Actuator_Disable(hold, entity, body, actuator);
    }

    const float low = hold->turnStrength * 0.18f;
    const float high = std::max(hold->turnStrength * 0.5f, low);
    const float wanted = -((hold->turnTime * 1.5f - hold->timeLeft) * 0.0464f - hold->turnTime * 0.165f);
    actuator->linearDamping = 0.8f;
    actuator->linearSmoothing = 0.8f;
    actuator->linearPeriod = std::min(std::max(wanted, low), high);
    actuator->angularDamping = actuator->linearDamping;
    actuator->torqueSmoothing = actuator->linearSmoothing;
    actuator->angularPeriod = actuator->linearPeriod;
    actuator->inverseAngularPeriodSquared = actuator->inverseLinearPeriodSquared;
    actuator->inverseAngularPeriod = actuator->inverseLinearPeriod;
}

// 0x822AB018
bool Quat_IsNearlySame(const Vec4& a, const Vec4& b)
{
    constexpr float kMatches = 0.99f;
    constexpr Vec4 kAxes[3] = {{0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}};
    for (const Vec4& axis : kAxes)
    {
        if (!(Dot3(Quat_Rotate(a, axis), Quat_Rotate(b, axis)) >= kMatches))
            return false;
    }
    return true;
}

// 0x822AAA10. The rotation without the swing that takes the axis to where it ends up is the turn about it.
float Quat_GetTwistAngle(const Vec4& rotation, const Vec4& axis)
{
    constexpr float kSmall = 0.001f;
    const Vec4 rotated = Quat_Rotate(rotation, axis);
    const float cosine = Dot3(axis, rotated);
    Vec4 swing{0.0f, 0.0f, 0.0f, 1.0f};
    if (cosine + 1.0f < kSmall)
    {
        const bool sameSign = (0.0f > axis.y) == (0.0f > axis.z);
        const Vec4 across = Vec3_Normalize(sameSign ? Vec4{axis.y + axis.z, -axis.x, -axis.x, 0.0f}
                                                    : Vec4{axis.y - axis.z, -axis.x, axis.x, 0.0f});
        swing = Vec4{across.x, across.y, across.z, 0.0f};
    }
    else if (cosine - 1.0f <= -kSmall)
    {
        const Vec4 across = Vec3_Normalize(Vec3_Cross(axis, rotated));
        const float half = Math_Acos(cosine) * 0.5f;
        const float sine = std::sin(half);
        swing = Vec4{across.x * sine, across.y * sine, across.z * sine, std::cos(half)};
    }

    const float square = Dot3(swing, swing) + swing.w * swing.w;
    const Vec4 inverse = square > 0.0f ? Vec4{-swing.x / square, -swing.y / square, -swing.z / square, swing.w / square}
                                       : Vec4{};
    const Vec4 twist = Quat_Multiply(inverse, rotation);
    const auto near = [&twist](float w) {
        return std::fabs(twist.x) <= kSmall && std::fabs(twist.y) <= kSmall && std::fabs(twist.z) <= kSmall &&
               std::fabs(twist.w - w) <= kSmall;
    };
    if (near(1.0f) || near(-1.0f))
        return 0.0f;
    const float angle = 2.0f * Math_Acos(twist.w);
    return Dot3(twist, axis) * twist.w < 0.0f ? -angle : angle;
}

// 0x82218998
void avatar_StepActuator(Entity* entity)
{
    void* const body = entity->rigidBody;
    if (!body || !HavokEntity_World(body) || entity->isHeldByActuator)
        return;
    avatar_FollowNetTarget(entity);
    if (HavokEntity_MotionType(body) == kMotionFixed)
        return;
    if (!entity->actuator)
    {
        if (!entity->hasNewTarget)
            return;
        Entity_MakeActuator(entity);
    }
    Actuator* const actuator = EntityActuator(entity);
    actuator->neverHolds = entity->neverHolds;
    if (entity->settleTimeLeft > 0.0f)
    {
        avatar_StepSettling(entity);
        return;
    }
    if (entity->stopsActuator || entity->keepsActuatorOff)
    {
        if (actuator->isActive)
            TurnOff(actuator, 0);
        entity->stopsActuator = 0;
    }
    if (entity->hasNewTarget || (entity->holdsTarget && !actuator->isActive && !entity->keepsActuatorOff))
        avatar_ApplyActuatorTarget(entity);
}

// 0x8221CB58
void avatar_FollowNetTarget(Entity* entity)
{
    constexpr int32_t kVehicleType = 0x181;
    constexpr uint32_t kVehicleKeepsGravity = 0x28; // of a vehicle's vehicleState
    if (!entity->followsNet || (entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0))
        return;
    if (!entity->actuator)
        Entity_MakeActuator(entity);
    Actuator* const actuator = EntityActuator(entity);
    if (!entity->chasesNetTarget)
    {
        TurnOff(actuator, entity->tag == kVehicleType ? !(entity->vehicleState & kVehicleKeepsGravity) : 1);
        return;
    }
    if (!entity->netTargetIsNew)
        return;

    hkpEntity_Activate(entity->rigidBody);
    if (entity->netHasSpeeds)
    {
        constexpr uint32_t kSettleTime = 1000;
        hkpEntity_Activate(actuator->entity);
        actuator->targetPosition = entity->netPosition;
        actuator->targetVelocity = entity->netVelocity;
        actuator->matchesTargetVelocity = 1;
        actuator->targetRotation = entity->netRotation;
        actuator->movesAngular = 1;
        actuator->targetAngularVelocity = entity->netAngularVelocity;
        actuator->movesLinear = 1;
        actuator->Activate();
        const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
        const auto elapsed = static_cast<uint32_t>(now - static_cast<uint64_t>(entity->netUpdateTime));
        float scale = 1.0f; // flt_82D9F97C
        if (static_cast<uint32_t>(entity->netUpdateTime) != 0 && elapsed < kSettleTime)
            scale = Math_Remap(static_cast<float>(elapsed), 0.0f, static_cast<float>(kSettleTime), 0.5f, 1.0f);
        actuator->linearDamping = scale;
        actuator->linearSmoothing = 0.6f; // flt_82D9F978
        actuator->linearPeriod = entity->netLinearPeriod;
        actuator->angularDamping = scale;
        actuator->torqueSmoothing = 0.0f; // flt_82D9F984
        actuator->angularPeriod = entity->netAngularPeriod;
    }
    else
    {
        Actuator_SetTargets(actuator, entity->netPosition, entity->netRotation);
    }
    actuator->forceScale = entity->netForceScale;
    entity->netFollowTime = std::max(entity->netLinearPeriod, entity->netAngularPeriod);
    entity->netTargetIsNew = 0;
}

// 0x8229F890. Gives its actuator the position, the rotation or both.
void avatar_ApplyActuatorTarget(Entity* entity)
{
    Actuator* const actuator = EntityActuator(entity);
    actuator->forceScale = entity->targetForceScale;
    actuator->linearDamping = entity->targetLinearDamping;
    actuator->linearSmoothing = entity->targetLinearSmoothing;
    actuator->linearPeriod = entity->targetLinearPeriod;
    actuator->angularDamping = entity->targetAngularDamping;
    actuator->torqueSmoothing = entity->targetTorqueSmoothing;
    actuator->angularPeriod = entity->targetAngularPeriod;
    if (entity->turnsToTarget)
    {
        if (entity->movesToTarget)
            Actuator_SetTargets(actuator, entity->targetPosition, entity->targetRotation);
        else
            Actuator_SetTurnTarget(actuator, entity->targetRotation);
    }
    else if (entity->movesToTarget)
    {
        void* const body = actuator->entity;
        hkpEntity_Activate(body);
        actuator->targetPosition = entity->targetPosition;
        actuator->matchesTargetVelocity = 0;
        actuator->velocity = HavokRigidBody_LinearVelocity(body);
        actuator->movesAngular = 0;
        actuator->movesLinear = 1;
        actuator->Activate();
    }
    entity->holdsTarget = 1;
    entity->hasNewTarget = 0;
}

// 0x8229F290. Eases its speed off and stands it upright over settleTime, then holds it where it is.
void avatar_StepSettling(Entity* entity)
{
    Actuator* const actuator = EntityActuator(entity);
    if (entity->keepsActuatorOff)
    {
        TurnOff(actuator, 0);
        return;
    }
    if (!actuator->isActive)
    {
        actuator->angularDamping = 1.0f;
        actuator->torqueSmoothing = 0.5f;
        actuator->angularPeriod = entity->settleTime;
    }
    if (entity->settleTimeLeft != 0.0f)
        entity->settleTimeLeft = std::max(entity->settleTimeLeft - entity->frameTime, 0.0f);
    const float done = entity->settleTime == 0.0f ? 1.0f : 1.0f - entity->settleTimeLeft / entity->settleTime;
    if (done == 1.0f)
    {
        entity->holdsTarget = 0;
        entity->stopsActuator = 1;
        entity->hasNewTarget = 1;
        entity->movesToTarget = 1;
        entity->turnsToTarget = 0;
        entity->targetPosition = entity->position;
        entity->targetLinearDamping = 1.0f;
        entity->targetLinearSmoothing = 0.1f;
        entity->targetLinearPeriod = 0.0f;
        return;
    }
    const Vec4 velocity = HavokRigidBody_LinearVelocity(entity->rigidBody);
    const Vec4 centre = HavokRigidBody_GetCurrentPosition(entity->rigidBody);
    const float step = (1.0f - done) * entity->frameTime;
    const Vec4 position{centre.x + velocity.x * step, centre.y + velocity.y * step, centre.z + velocity.z * step,
                        centre.w + velocity.w * step};
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    const float upright[3] = {0.0f, angles[1], 0.0f};
    actuator->linearDamping = 1.0f;
    actuator->linearSmoothing = 0.5f;
    actuator->linearPeriod = entity->settleTime;
    Actuator_SetTargets(actuator, position, Quat_FromEuler(upright));
    entity->holdsTarget = 1;
}

// 0x822167B0
void avatar_UpdateRagdollPoses(Entity* entity)
{
    EntityRagdoll* const bodies = entity->ragdoll;
    if (!bodies || !entity->ragdollNode)
        return;
    for (auto i = static_cast<int32_t>(bodies->ragdoll->entryCount) - 1; i >= 0; --i)
        bodies->bodies[i].pose = HavokRigidBody_GetTransformNow(bodies->bodies[i].rigidBody);

    const PhysicsPoseNode* const node = entity->ragdollNode;
    const EntityRagdoll* const chain = node->bodies;
    if (chain->keyframesRoot[0])
    {
        void* const root = chain->bodies[chain->ragdoll->rootEntry->bodyIndex].rigidBody;
        if (HavokEntity_MotionType(root) == kMotionKeyframed)
        {
            const Vec4 position = node->rootBonePosition;
            hkpKeyFrameUtility_applyHardKeyFrame(&position, &node->rootBoneRotation, 1.0f / node->entity->frameTime, root);
        }
    }
    entity->transform = bodies->bodies[bodies->ragdoll->rootEntry->bodyIndex].pose;
}

// 0x8229EF18. A vehicle split off another collides as layer 6 until it's clear of everything.
void avatar_UpdateGhost(Entity* entity)
{
    constexpr uint32_t kSplitInfo = 6;
    constexpr uint32_t kSeeThrough = 0x20; // drawFlags
    void* const body = entity->rigidBody;
    if (!body)
        return;
    if (entity->isGhost && !entity->isGhostApplied)
    {
        entity->isGhostApplied = 1;
        entity->ghostSavedFilterInfo = HavokEntity_FilterInfo(body);
        SetFilterInfo(HavokEntity_World(body), body, kSplitInfo);
    }
    if (!entity->isGhost && entity->isGhostApplied)
    {
        entity->isGhostApplied = 0;
        SetFilterInfo(HavokEntity_World(body), body, entity->ghostSavedFilterInfo);
    }
    if (!entity->isGhostApplied || entity->ghostTimeLeft == 0.0f)
        return;
    entity->ghostTimeLeft = std::max(entity->ghostTimeLeft - entity->frameTime, 0.0f);
    if (entity->ghostTimeLeft != 0.0f)
        return;
    if (!Entity_IsClearAt(entity, body, 0, entity->ghostSavedFilterInfo, entity->position, entity->rotation))
    {
        entity->ghostTimeLeft = 1.0f;
        return;
    }
    SetFilterInfo(t_threadContext.world, body, entity->ghostSavedFilterInfo);
    entity->colour.w = entity->savedOpacity;
    entity->colourWeight = 1.0f;
    if (entity->savedOpacity >= 1.0f)
        entity->drawFlags &= ~kSeeThrough;
    else
        entity->drawFlags |= kSeeThrough;
    entity->isGhostApplied = 0;
    entity->isGhost = 0;
}

// 0x822AC980
bool Entity_IsClearAt(Entity* entity, void* body, int32_t ignoresUnmovable, uint32_t filterInfo, const Vec4& position,
                              const Vec4& rotation)
{
    if (!body)
        body = entity->rigidBody;
    if (!body)
        return true;
    OtherBodyPairCollector collector;
    collector.testedBody = body;
    collector.ignoresUnmovable = ignoresUnmovable;
    Matrix44 transform{};
    hkRotation_setFromQuaternion(&transform, &rotation);
    transform.r[3] = position;
    HavokCollidable collidable;
    hkpCollidable_Ctor(&collidable, HavokEntity_Shape(body), &transform);
    HavokCollidable_SetFilterInfo(&collidable, filterInfo == 0xFFFFFFFF ? HavokEntity_FilterInfo(body) : filterInfo);
    hkpWorld__getPenetrations(entity->world->physics.havokWorld, &collidable, &collector);
    return collector.endsEarly == 0;
}
