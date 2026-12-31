#include "game/avatar_bodies.h"

#include <algorithm>

#include "core/asset_key.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/io/asset_database.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/thread_context.h"
#include "game/activation_table.h"
#include "game/actor_body_rigid.h"
#include "game/asset_handlers.h"
#include "game/avatar_physics.h"
#include "game/break_off_parts.h"
#include "game/engine.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/physics_system.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"
#include "libraries/havok.h"

// 0x82CED690, its initializer.
AssetId g_trophyHouseHavokAsset = AssetId_FromName( // 0x82E1B420
    "aid_havok_banjox_background_showdowntown_showdowntownreferences_mainfeatures_trophyhouse", 0);
// 0x82CED6C8, its initializer.
AssetId g_trophyHouseDlcHavokAsset = AssetId_FromName("aid_havok_banjoxdlc_background_showdowntown_references_goldtthouse", 0); // 0x82E1B424

namespace
{
constexpr uint8_t kMotionKeyframed = 6;
constexpr uint8_t kMotionFixed = 7;
constexpr uint32_t kFilterBody = 2;
constexpr uint32_t kFilterReplay = 29;
// HavokAsset::loaderKind.
constexpr int32_t kAssetShapes = 1;
constexpr int32_t kAssetMesh = 3;
constexpr int32_t kAssetPackfile = 4;
constexpr int32_t kAssetMeshChunk = 5;

// Chunk 7: per attachment of the model, the Havok assets of its frames. Its words are the asset's addresses.
struct AttachmentAsset
{
    uint32_t unk00;
    AssetId asset; // 0x04
};
struct AttachmentAssets
{
    uint32_t assets;    // 0x00, AttachmentAsset entries, or 0
    int32_t assetCount; // 0x04, their count
};
struct AttachmentAssetsChunk
{
    uint32_t attachments;    // 0x00, AttachmentAssets entries
    int32_t attachmentCount; // 0x04, their count
};

template <typename T>
T* CaffAt(uint32_t address)
{
    return reinterpret_cast<T*>(Caff_Pointer(address));
}

template <typename T>
const T* FindChunk(const HavokAsset* asset, uint32_t type)
{
    const auto* const chunks = CaffAt<const HavokAssetChunk>(asset->chunkTable);
    for (uint32_t i = 0; i < asset->chunkCount; ++i)
    {
        if (chunks[i].type == type)
            return CaffAt<const T>(chunks[i].data);
    }
    return nullptr;
}

bool InReplay()
{
    const LevelScript* const script = Level_CurrentScript();
    return script && script->isReplay;
}

// With a session player whose flag is set, the trophy house's id gives the DLC house's, as for its model.
const AssetId* SwappedAsset(const AssetId* id)
{
    constexpr uint32_t kFlagHouseSwap = 0x9D * 8 + 3;
    if (g_loadedDlcCount <= 0 || !g_session.hasFirstPlayer)
        return id;
    const ProfileVolatileData* const flags = g_session.players[0]->flags;
    if (!(flags->data[kFlagHouseSwap >> 3] & (1 << (kFlagHouseSwap & 7))))
        return id;
    return Movie_SameAsset(&g_trophyHouseHavokAsset, id) ? &g_trophyHouseDlcHavokAsset : id;
}

// Gives the entity what the Havok asset has for the attachment placed at the frame: a fixed body and its systems.
void AddAttachmentAsset(Entity* entity, ModelInstanceAttachment* attachment, const AssetId& id, const Matrix44& frame,
                        bool scaled)
{
    constexpr uint32_t kChunkRagdoll = 5;
    constexpr uint32_t kPropertyAsset = 0x2012; // the id the body came from
    constexpr uint32_t kAttachmentPlacedAlone = 0x80000000;
    auto* const asset = static_cast<HavokAsset*>(Asset_Get(&id, 0));
    if ((!asset->physicsData && !asset->mainObject) || FindChunk<uint8_t>(asset, kChunkRagdoll))
    {
        Asset_Release(asset);
        return;
    }

    const Matrix44 placed = Matrix44_Multiply(frame, entity->transform);
    auto* const entry = static_cast<EntityBodyPart*>(InlineArray_Push(&entity->bodyPartList));
    entry->attachment = attachment;
    entry->body = nullptr;
    if (asset->mainObject)
    {
        const void* const shape = asset->loaderKind == kAssetMeshChunk
                                      ? HavokAsset_LoadMeshChunkShape(asset, HavokAsset_FindMeshChunk(asset))
                                      : Caff_Pointer(asset->mainObject);
        Matrix44 turned = placed;
        if (scaled)
        {
            for (int i = 0; i < 3; ++i)
                turned.r[i] = Vec3_Normalize(turned.r[i]);
        }
        HavokReferencedObject* const body =
            RigidBody_CreateFixed(static_cast<const HavokReferencedObject*>(shape), entity, entity->friction,
                                  entity->restitution, placed.r[3], Quat_Normalize(Quat_FromMatrix(turned)));
        entry->body = reinterpret_cast<HavokRigidBody*>(body);
        if (InReplay())
            HavokEntity_SetFilterInfo(body, kFilterReplay);
        hkpWorldObject_AddProperty(body, kPropertyAsset,
                                   static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(id))));
        hkpWorld_AddEntity(entity->world->physics.havokWorld, body, 1);
    }

    if (asset->physicsData)
    {
        attachment->flags |= kAttachmentPlacedAlone;
        int32_t count = 0;
        HavokReferencedObject** const systems = HavokPhysicsData_Systems(Caff_Pointer(asset->physicsData), &count);
        for (int32_t i = 0; i < count; ++i)
        {
            auto** const slot = static_cast<HavokReferencedObject**>(InlineArray_Push(&entity->physicsSystemList));
            HavokReferencedObject* const system = PhysicsSystem_Clone(systems[i]);
            Entity_AddPhysicsSystem(entity, entry->body, asset, attachment->instance, system, placed, attachment, 0, 0,
                                     0);
            *slot = system;
        }
    }
    if (asset->physicsSystem)
    {
        attachment->flags |= kAttachmentPlacedAlone;
        auto** const slot = static_cast<HavokReferencedObject**>(InlineArray_Push(&entity->physicsSystemList));
        HavokReferencedObject* const system = PhysicsSystem_Clone(CaffAt<HavokReferencedObject>(asset->physicsSystem));
        const auto* const chunk = static_cast<const HavokPhysicsChunk*>(HavokAsset_FindPhysicsChunk(asset));
        Entity_AddPhysicsSystem(entity, entry->body, asset, attachment->instance, system, placed, attachment,
                                 chunk->partKeys, chunk->indices, chunk->indexCount);
        *slot = system;
    }
    entry->asset = asset;
}

// The mass properties the asset has for the mass; false when it's of a kind that has none.
bool AssetMassProperties(HavokAsset* asset, float mass, HavokMassProperties* out)
{
    *out = HavokMassProperties{};
    if (asset->loaderKind == kAssetShapes)
    {
        HavokShapesChunk_GetMassProperties(HavokAsset_FindShapesChunk(asset), out, mass);
        return true;
    }
    if (asset->loaderKind == kAssetPackfile)
    {
        HavokPackfileChunk_GetMassProperties(HavokAsset_FindPackfileChunk(asset), out, mass);
        return true;
    }
    if (asset->loaderKind != kAssetMesh)
        return false;
    const HavokMeshChunk* const chunk = HavokAsset_FindMeshChunk(asset);
    out->volume = chunk->volume;
    out->mass = mass;
    out->centerOfMass = Vec4{chunk->centerOfMass[0], chunk->centerOfMass[1], chunk->centerOfMass[2], chunk->centerOfMass[3]};
    out->inertiaTensor[0].x = chunk->inertiaTensor[0][0] * mass;
    out->inertiaTensor[1].y = chunk->inertiaTensor[1][1] * mass;
    out->inertiaTensor[2].z = chunk->inertiaTensor[2][2] * mass;
    return true;
}

HavokReferencedObject* CreateMovingBody(Entity* entity, const HavokReferencedObject* shape, HavokMassProperties* mass)
{
    mass->centerOfMass.x += entity->centerOfMassOffset.x;
    mass->centerOfMass.y += entity->centerOfMassOffset.y;
    mass->centerOfMass.z += entity->centerOfMassOffset.z;
    mass->centerOfMass.w += entity->centerOfMassOffset.w;
    return RigidBody_CreateDynamic(shape, entity, InReplay() ? kFilterReplay : kFilterBody, mass, entity->friction,
                                   entity->restitution, entity->transform.r[3],
                                   Quat_Normalize(Quat_FromMatrix(entity->transform)));
}

void CreateBodyFromAsset(Entity* entity, HavokAsset* asset)
{
    HavokReferencedObject* const shape =
        asset->loaderKind == kAssetMeshChunk
            ? static_cast<HavokReferencedObject*>(
                  HavokAsset_LoadMeshChunkShape(asset, HavokAsset_FindMeshChunk(asset)))
            : HavokAsset_GetScaledShape(asset, Vec4{entity->scaleX, entity->scaleY, entity->scaleZ, entity->scaleW});
    if (!shape)
        return;
    entity->havokAssetKind = asset->loaderKind;
    const float mass = entity->mass;
    HavokMassProperties properties;
    HavokReferencedObject* body;
    if (mass != 0.0f && AssetMassProperties(asset, mass, &properties))
    {
        body = CreateMovingBody(entity, shape, &properties);
    }
    else
    {
        entity->fixedCount = 1;
        body = RigidBody_CreateFixed(shape, entity, entity->friction, entity->restitution, entity->transform.r[3],
                                     Quat_Normalize(Quat_FromMatrix(entity->transform)));
        if (mass != 0.0f && InReplay())
            HavokEntity_SetFilterInfo(body, kFilterReplay);
    }
    entity->shape = shape;
    entity->rigidBody = body;
    if (reinterpret_cast<uint8_t*>(shape) != Caff_Pointer(asset->mainObject))
        HavokReferencedObject_RemoveReference(shape);
}

void CreateBodyFromReplay(Entity* entity)
{
    constexpr int32_t kReplayKindActor = 17;
    constexpr float kMargin = 0.05f;
    constexpr float kCapsuleMass = 30.0f;
    constexpr int32_t kCapsuleSize = 64;
    constexpr int32_t kShapeMemoryClass = 39;
    const ReplayObject* const object = ReplayObjects_FindByKey(Level_CurrentScript(), entity);
    if (!object || object->kind != kReplayKindActor)
        return;
    const float height = object->bodyHeight;
    const float radius = object->bodyRadius;
    const Vec4 top{0.0f, std::max(height - (radius + kMargin) * 2.0f, 0.01f), 0.0f, 0.0f};
    const Vec4 bottom{0.0f, 0.0f, 0.0f, 0.0f};
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kCapsuleSize, kShapeMemoryClass);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kCapsuleSize;
    HavokReferencedObject* const shape = hkpCapsuleShape_ctor(memory, top, bottom, radius - kMargin);
    HavokMassProperties mass{};
    hkpInertiaTensorComputer_computeCapsule(&top, &bottom, radius - kMargin, kCapsuleMass, &mass);
    HavokReferencedObject* const body = CreateMovingBody(entity, shape, &mass);
    HavokReferencedObject_RemoveReference(shape);
    entity->shape = shape;
    entity->rigidBody = body;
}

void MakeFixed(const Entity* entity, HavokRigidBody* body)
{
    const uint8_t motion = HavokEntity_MotionType(body);
    if (motion != kMotionFixed && motion != kMotionKeyframed)
    {
        hkpRigidBody_SetMotionType(body, kMotionFixed, 1, 0);
        HavokEntity_SetQuality(body, 1);
    }
    HavokBreakOffUtil_StopWatching(entity->world->physics.breakOffUtil, body);
    HavokEntity_SetFilterInfo(body, 1);
}
} // namespace

// 0x822AB560
void avatar_CreateRigidBody(Entity* entity)
{
    constexpr uint32_t kBodyInWorld = 1; // bodyFlags
    constexpr uint32_t kBodyFromAsset = 8;
    constexpr uint32_t kEntityHeldFixed = 0x20000; // typeBits
    if (entity->havokAsset && !entity->rigidBody && (entity->bodyFlags & kBodyFromAsset))
        CreateBodyFromAsset(entity, entity->havokAsset);
    if (!entity->rigidBody && InReplay())
        CreateBodyFromReplay(entity);

    void* const body = entity->rigidBody;
    if (body && (entity->bodyFlags & kBodyInWorld))
    {
        hkpRigidBody_setPositionAndRotation(body, &entity->position, &entity->rotation);
        if (HavokEntity_MotionType(body) != kMotionFixed)
            HavokRigidBody_SetVelocities(body, entity->velocity, entity->angularVelocity);
        WorldPhysics_AddBody(&entity->world->physics, body, (~entity->bodyFlags >> 9) & 1);
        if ((entity->typeBits & kEntityHeldFixed) && ++entity->fixedCount == 1)
        {
            entity->newMotionType = kMotionFixed;
            entity->setsMotionType = 1;
            entity->laterMotionType = HavokEntity_MotionType(body);
        }
    }
    avatar_UpdateCollisionFilter(entity);
}

// 0x822AE098
void avatar_CreateAttachmentBodies(Entity* entity, ModelInstance* model, const AssetId* id, int32_t depth)
{
    constexpr uint32_t kChunkAttachments = 7;
    constexpr uint32_t kHavokAssetType = 5;
    constexpr uint32_t kAttachmentNoBodies = 0x18000000; // either of two flags
    if (id)
        id = SwappedAsset(id);
    if (!model)
        return;

    HavokAsset* asset = nullptr;
    if (id)
        asset = static_cast<HavokAsset*>(Asset_Get(id, 0));
    else if (!depth)
        asset = entity->havokAsset;
    if (asset)
    {
        if (const auto* const list = FindChunk<AttachmentAssetsChunk>(asset, kChunkAttachments))
        {
            const auto* const records = CaffAt<const AttachmentAssets>(list->attachments);
            for (int32_t i = 0; i < list->attachmentCount; ++i)
            {
                ModelInstanceAttachment* const attachment = &model->attachments[i];
                if (!records[i].assets || (attachment->flags & kAttachmentNoBodies))
                    continue;
                const auto* const entries = CaffAt<const AttachmentAsset>(records[i].assets);
                for (int32_t j = 0; j < records[i].assetCount; ++j)
                {
                    const AssetKey key(entries[j].asset);
                    if (FileManager_Contains(&key, kAssetDatabaseAny))
                        AddAttachmentAsset(entity, attachment, entries[j].asset, attachment->firstFrame[j], true);
                    // The Xbox passes the first entry's id here for every frame.
                    avatar_CreateAttachmentBodies(entity, attachment->instance, &entries[0].asset, depth + 1);
                }
            }
            if (id)
                Asset_Release(asset);
            return;
        }
        if (id)
            Asset_Release(asset);
    }

    for (int32_t i = 0; i < model->attachmentCount; ++i)
    {
        ModelInstanceAttachment* const attachment = &model->attachments[i];
        if (attachment->firstChild || (attachment->flags & kAttachmentNoBodies))
            continue;
        ModelInstance* const own = attachment->instance;
        if (own->assetId)
        {
            AssetId havokId = own->assetId;
            AssetId_SetType(&havokId, kHavokAssetType);
            const AssetKey key(havokId);
            if (FileManager_Contains(&key, kAssetDatabaseAny))
            {
                const auto frames = static_cast<int32_t>(attachment->lastFrame - attachment->firstFrame) + 1;
                for (int32_t j = 0; j < frames; ++j)
                    AddAttachmentAsset(entity, attachment, havokId, attachment->firstFrame[j], false);
            }
        }
        avatar_CreateAttachmentBodies(entity, own, nullptr, depth + 1);
    }
}

// 0x822ADDD0
void avatar_MakeAllBodiesFixed(Entity* entity)
{
    for (EntityBodyPart* entry = entity->bodyParts; entry < entity->bodyPartsEnd; ++entry)
    {
        if (entry->body)
            MakeFixed(entity, entry->body);
    }
    for (MovingPart* entry = entity->movingParts; entry < entity->movingPartsEnd; ++entry)
    {
        if (entry->body)
            MakeFixed(entity, entry->body);
    }
}
