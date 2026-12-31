#include "game/avatar_spinbad.h"

#include <cmath>

#include "core/asset_id.h"
#include "core/asset_key.h"
#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/io/asset_database.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/math.h"
#include "core/thread_context.h"
#include "game/actuator.h"
#include "game/asset_handlers.h"
#include "game/avatars_banjoland.h"
#include "game/avatars_misc_util.h"
#include "game/vehicle_block_math.h"
#include "game/worlds.h"
#include "libraries/havok.h"

using namespace avatars_misc;

namespace
{
EntityAvatarSpinbadState& Fields(Entity* entity)
{
    return entity->spinbad;
}

HavokReferencedObject* NewSphere(float radius)
{
    constexpr int32_t kSphereSize = 32;
    constexpr int32_t kShapeMemoryClass = 39;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kSphereSize, kShapeMemoryClass);
    hkpSphereShape_ctor(static_cast<HavokSphereShape*>(memory), radius);
    auto* const shape = static_cast<HavokReferencedObject*>(memory);
    shape->memSizeAndFlags = kSphereSize;
    return shape;
}

// The mass properties of the asset's shape.
HavokMassProperties AssetMass(HavokAsset* asset, float mass)
{
    constexpr int32_t kLoadedShapes = 1;
    constexpr int32_t kLoadedShapesAlso = 2;
    HavokMassProperties properties{};
    if (asset->loaderKind == kLoadedShapes || asset->loaderKind == kLoadedShapesAlso)
    {
        HavokShapesChunk_GetMassProperties(HavokAsset_FindShapesChunk(asset), &properties, mass);
        return properties;
    }
    const HavokMeshChunk* const chunk = HavokAsset_FindMeshChunk(asset);
    properties.volume = chunk->volume;
    properties.mass = mass;
    properties.centerOfMass = Vec4{chunk->centerOfMass[0], chunk->centerOfMass[1], chunk->centerOfMass[2], chunk->centerOfMass[3]};
    properties.inertiaTensor[0].x = chunk->inertiaTensor[0][0] * mass;
    properties.inertiaTensor[1].y = chunk->inertiaTensor[1][1] * mass;
    properties.inertiaTensor[2].z = chunk->inertiaTensor[2][2] * mass;
    return properties;
}

// A dynamic body on the shape, where the cinfo's constructor puts it.
HavokReferencedObject* NewBody(Entity* entity, const HavokReferencedObject* shape, const HavokMassProperties& mass,
                               float friction, float restitution)
{
    constexpr int8_t kMotionDynamic = 1;
    constexpr int32_t kBodySize = 0x200;
    constexpr int32_t kBodyMemoryClass = 45;
    HavokRigidBodyCinfo info;
    hkpRigidBodyCinfo_ctor(&info);
    info.shape = shape;
    for (int32_t i = 0; i < 3; ++i)
        info.inertiaTensor[i] = mass.inertiaTensor[i];
    info.centerOfMass = mass.centerOfMass;
    info.mass = mass.mass;
    info.materialAndLimits[2] = friction;
    info.materialAndLimits[3] = restitution;
    info.motionType = kMotionDynamic;
    info.quality = 4;
    info.contactShapeKeyCount = 2;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kBodySize, kBodyMemoryClass);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kBodySize;
    HavokReferencedObject* const body = hkpRigidBody_ctorWithCinfo(memory, &info);
    HavokWorldObject_SetUserData(body, entity);
    return body;
}
} // namespace

// 0x8242B078
const ObjectClass* EntityAvatarSpinbad_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = avatarSubclass_GetSize;
        table.init = EntityAvatarSpinbad_Init;
        table.destroy = EntityAvatarSpinbad_Destroy;
        table.handleMessage = EntityAvatarSpinbad_HandleMessage;
        table.step = EntityAvatarSpinbad_Step;
        table.stepAfterPhysics = EntityAvatarSpinbad_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x8242B108. Without a shape in its asset its body is a sphere.
int32_t EntityAvatarSpinbad_Init(Object* object, const ObjCreateParams* params)
{
    constexpr float kRadius = 1.0f;
    Entity* const entity = AsEntity(object);
    EntityAvatarSpinbadState& own = Fields(entity);
    const auto& avatar = *static_cast<const AvatarParams*>(params);
    if (avatar.modelId)
    {
        AssetId id = avatar.modelId;
        AssetId_SetType(&id, AssetType_Havok);
        const AssetKey key(id);
        if (FileManager_Contains(&key, kAssetDatabaseAny))
            own.bodyAsset = static_cast<HavokAsset*>(Asset_Get(&id, 0));
    }
    HavokReferencedObject* shape = nullptr;
    if (own.bodyAsset)
        shape = reinterpret_cast<HavokReferencedObject*>(Caff_Pointer(own.bodyAsset->mainObject));
    HavokMassProperties mass{};
    if (shape)
    {
        mass = AssetMass(own.bodyAsset, avatar.mass);
    }
    else
    {
        shape = NewSphere(kRadius);
        hkpInertiaTensorComputer_computeSphere(kRadius, avatar.mass, &mass);
    }
    HavokReferencedObject* const body = NewBody(entity, shape, mass, avatar.friction, avatar.restitution);
    HavokReferencedObject_RemoveReference(shape);
    entity->shape = shape;
    entity->rigidBody = body;
    return 1;
}

// 0x8242B3C8
void EntityAvatarSpinbad_Destroy(Object* object)
{
    Entity* const entity = AsEntity(object);
    if (entity->rigidBody)
    {
        hkReferencedObject_removeReference(entity->rigidBody);
        entity->rigidBody = nullptr;
    }
    if (HavokAsset* const asset = Fields(entity).bodyAsset)
        Asset_Release(asset);
}

// 0x8242B418. As on the Xbox, whatever it finds any way off is forgotten again, which keeps it from moving.
void EntityAvatarSpinbad_Step(Entity* entity, GameWorld* world)
{
    constexpr int32_t kTargetType = 36;
    EntityAvatarSpinbadState& own = Fields(entity);
    Entity* nearest = nullptr;
    float nearestSq = 999999.0f;
    for (const auto* entry = InlineArray_Begin<WorldObjectEntry>(world->objects);
         entry < InlineArray_End<WorldObjectEntry>(world->objects); ++entry)
    {
        auto* const other = reinterpret_cast<Entity*>(entry->object);
        if (other->type != kTargetType)
            continue;
        const Vec4 to = Vec4_Sub(entity->position, other->position);
        const float distanceSq = Vec4_Dot3(to, to);
        if (distanceSq < nearestSq)
        {
            nearest = other;
            nearestSq = distanceSq;
            own.targetPosition = other->position;
        }
    }
    if (nearest)
        own.targetDistance = std::sqrt(nearestSq);
    own.target = own.targetDistance > 0.0f ? nullptr : nearest;
    avatar_Step(entity, world);
}

// 0x8242B500
void EntityAvatarSpinbad_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    // The Xbox compares the cosine with 135 and 225 degrees in radians, so the first pair is always used.
    constexpr float kFrom = 2.3561945f;
    constexpr float kTo = 3.926991f;
    constexpr float kNoHopChance = 0.99f;
    constexpr float kHop = 200.0f;
    const EntityAvatarSpinbadState& own = Fields(entity);
    if (own.target)
    {
        void* const body = entity->rigidBody;
        const Vec4 velocity = Vec3_Normalize(HavokRigidBody_LinearVelocity(body));
        const Vec4 to = Vec3_Normalize(Vec4_Sub(own.targetPosition, entity->position));
        const Vec4 axis = Vec3_Cross(to, Vec4{0.0f, -1.0f, 0.0f, 0.0f});
        const float along = Vec4_Dot3(velocity, to);
        const bool turnBack = along >= kFrom && along <= kTo;
        const float frames = entity->frameTime * kXboxFrameRate;
        const Vec4 push = Vec4_Scaled(to, (turnBack ? 40.0f : 10.0f) * frames);
        const Vec4 spin = Vec4_Scaled(axis, (turnBack ? -10.0f : 10.0f) * frames);
        hkpRigidBody_applyLinearImpulse(body, &push);
        HavokRigidBody_ApplyAngularImpulse(body, &spin);
        if (BlockMath::RandomUnit() > Frame_KeepOver(kNoHopChance, entity->frameTime))
        {
            const Vec4 hop = Vec4_Scaled(kUnitY, kHop);
            hkpRigidBody_applyLinearImpulse(body, &hop);
        }
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x8242B750. The avatars' own handler doesn't get to put its body into the world.
void EntityAvatarSpinbad_HandleMessage(Object* object, void* message)
{
    if (static_cast<const WorldMessage*>(message)->type != kObjMsgAvatarSceneInsertHavok)
        avatar_HandleMessage(object, message);
}
