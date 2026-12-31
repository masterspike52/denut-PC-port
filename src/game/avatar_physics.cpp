#include "game/avatar_physics.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <deque>

#include "core/array.h"
#include "core/asset_key.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/io/asset_database.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/anim_layers.h"
#include "game/asset_handlers.h"
#include "game/avatar_navigation.h"
#include "game/collision_attach.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/objects.h"
#include "game/physics_sounds.h"
#include "game/r1_audio.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_spawn.h"
#include "game/water_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"

namespace
{
constexpr uint8_t kMotionCharacter = 9; // an hkpMotion's type
constexpr Vec4 kIdentityRotation{0.0f, 0.0f, 0.0f, 1.0f};
constexpr Vec4 kOnes{1.0f, 1.0f, 1.0f, 1.0f};
constexpr size_t kPhysicsSoundEntrySize = 72;

// The start of a record of a probe asset's section 3; the records are 204 bytes, after its count and two words.
struct ProbeRecord
{
    int32_t position[3];
    uint32_t rotation; // 0x0C, an index into kBlockTurns
    float size[3];     // 0x10
};
constexpr size_t kProbeRecordsOffset = 0x0C;
constexpr size_t kProbeRecordSize = 0xCC;
constexpr size_t kProbeRecordKind = 0x20;
constexpr size_t kProbeRecordFloats = 0x24;
constexpr size_t kProbeRecordFaces = 0x3C;
constexpr int kProbeFaces = 6;
constexpr int32_t kProbeSphere = 10; // a record's kind
constexpr int32_t kProbeBox = 11;    // likewise

template <typename T>
T Read(const uint8_t* p)
{
    T value;
    std::memcpy(&value, p, sizeof(value));
    return value;
}

const uint32_t* SoundCue(const SwingSound* sound, size_t offset)
{
    return reinterpret_cast<const uint32_t*>(g_interactSounds +
                                             kPhysicsSoundEntrySize * static_cast<size_t>(sound->soundEntry) + offset);
}

void SetSlider(AudioEmitterHandle* handle, const char* name, float value)
{
    AudioEmitter_SetSliderValue(handle->emitter, name, value);
    LevelScript_RecordCueSlider(handle->emitter, name);
}
} // namespace

// 0x8229E7A8
void avatar_InitPhysics(Entity* entity, const AvatarParams* params)
{
    if (!entity->havokAsset)
    {
        constexpr uint32_t kHavokAssetType = 5;
        AssetId id = params->havokId;
        if (!id && params->modelId)
        {
            id = params->modelId;
            AssetId_SetType(&id, kHavokAssetType);
        }
        if (id)
        {
            const AssetKey key(id);
            if (FileManager_Contains(&key, kAssetDatabaseAny))
                entity->havokAsset = static_cast<HavokAsset*>(Asset_Get(&id, 0));
        }
    }

    entity->rigidBody = nullptr;
    entity->bodyFlags = params->takesBodyFromAsset ? 9 : 1;
    if (params->bodyStartsActive)
        entity->bodyFlags |= 0x200;
    entity->havokAssetKind = 0;
    entity->collidesCount = 1;
    entity->keyframedCount = 0;
    entity->savedFilterInfo = 0;
    entity->savedMotionType = 0;
    entity->mass = params->mass;
    entity->centerOfMassOffset = Vec4{params->centerOfMassOffset[0], params->centerOfMassOffset[1], params->centerOfMassOffset[2], 0.0f};
    entity->friction = params->friction;
    entity->restitution = params->restitution;

    InlineArray_Init(&entity->swings, sizeof(EntitySwing), 0, 0);
    InlineArray_Init(&entity->bodyListeners, sizeof(EntityBodyListener), 0, 0);
    InlineArray_Init(&entity->unk4C0, 64, 0, 0);
    entity->collisionFlags |= 1;
    CollisionInfo_Init(&entity->collisionInfo, params->hasCollisionSound ? params->collisionSoundName : nullptr, params->collisionEffectName, params->collisionDamageScale,
                       reinterpret_cast<GameWorld*>(Caff_Pointer(params->worldAddress)));
    avatar_InitNetMotion(entity);

    entity->makesProbe = static_cast<int32_t>(params->makesProbe);
    entity->sinks = params->isBuoyant == 0;
    entity->probeDragLevel = params->probeDragLevel;
    if (!entity->makesProbe)
    {
        entity->probe = nullptr;
        entity->probeAction = nullptr;
        entity->totalVolume = 0.0f;
        avatar_CreateProbeFromAsset(entity, &params->probeId, params->mass);
    }
    InlineArray_Init(&entity->waterContacts, sizeof(WaterContact), 8, 0);
    std::memset(entity->probeIdFlags, 0, sizeof(entity->probeIdFlags));

    InlineArray_Init(&entity->bodyPartList, sizeof(EntityBodyPart), 0, 0);
    InlineArray_Init(&entity->movingPartList, sizeof(MovingPart), 0, 0);
    InlineArray_Init(&entity->unk76C, sizeof(void*), 0, 0);
    InlineArray_Init(&entity->unk780, sizeof(void*), 0, 0);
    InlineArray_Init(&entity->physicsSystemList, sizeof(void*), 0, 0);
    if (params->ragdollId)
        entity->ragdollId = params->ragdollId;
    entity->shiftsCenterOfMass = 0;
    entity->takesCenterOfMass = 0;
    entity->restitutionOverride = FLT_MAX;
}

// 0x8229F0C0
void avatar_InitNetMotion(Entity* entity)
{
    entity->targetForceScale = kOnes;
    entity->followsNet = 0;
    entity->hasNetTransform = 0;
    entity->chasesNetTarget = 0;
    entity->netTargetIsNew = 0;
    entity->netHasSpeeds = 0;
    entity->keepsFollowingNet = 0;
    entity->netFollowTime = 0.0f;
    entity->netPosition = Vec4{};
    entity->netRotation = kIdentityRotation;
    entity->netVelocity = Vec4{};
    entity->netAngularVelocity = Vec4{};
    entity->netAcceleration = Vec4{};
    entity->netForceScale = kOnes;
    entity->netTransformTimes = new std::deque<uint64_t>;
    entity->netLinearPeriod = 0.2f;    // flt_82D9F980
    entity->netAngularPeriod = 0.128f; // flt_82D9F98C
    entity->netUpdateTime = 0;
}

// 0x822ACF50. All spheres or all boxes make the simple probes; anything else one of the asset's records.
void avatar_CreateProbeFromAsset(Entity* entity, const AssetId* id, float mass)
{
    if (!*id)
        return;
    constexpr int32_t kProbeSection = 3;
    auto* const asset = static_cast<const uint32_t*>(Asset_Get(id, 0));
    if (const uint32_t* const section = CellsAsset_GetSection(asset, kProbeSection))
    {
        const auto count = static_cast<int32_t>(section[0]);
        const uint8_t* const records = reinterpret_cast<const uint8_t*>(section) + kProbeRecordsOffset;
        bool spheres = true;
        bool boxes = true;
        float total = 0.0f;
        float sphereVolume = 0.0f;
        float boxVolume = 0.0f;
        for (int32_t i = 0; i < count; ++i)
        {
            const uint8_t* const record = records + kProbeRecordSize * static_cast<size_t>(i);
            const auto kind = Read<int32_t>(record + kProbeRecordKind);
            const auto* const size = reinterpret_cast<const float*>(record + offsetof(ProbeRecord, size));
            total += ProbeShape_GetVolume(static_cast<uint32_t>(kind));
            if (kind == kProbeSphere)
                sphereVolume += size[2] * size[1] * size[0] * 12.566371f * (1.0f / 3.0f);
            else
                spheres = false;
            if (kind == kProbeBox)
                boxVolume += size[2] * size[1] * size[0];
            else
                boxes = false;
        }

        RigidBodyProbe* probe;
        if (count <= 0 || spheres)
        {
            probe = new SphereBodyProbe;
            entity->totalVolume = sphereVolume;
        }
        else if (boxes)
        {
            probe = new BoxBodyProbe;
            entity->totalVolume = boxVolume;
        }
        else
        {
            const auto entries = static_cast<uint32_t>(count);
            probe = new VehicleBodyProbe(entries, 12 * entries, entries);
            entity->totalVolume = total;
        }
        entity->probe = probe;
        const float density = entity->totalVolume > 0.0f ? mass / entity->totalVolume : 100.0f;

        for (int32_t i = 0; i < count; ++i)
        {
            const uint8_t* const record = records + kProbeRecordSize * static_cast<size_t>(i);
            const auto* const at = reinterpret_cast<const int32_t*>(record);
            const auto* const size = reinterpret_cast<const float*>(record + offsetof(ProbeRecord, size));
            const auto kind = Read<uint32_t>(record + kProbeRecordKind);
            const auto turn = Read<uint32_t>(record + offsetof(ProbeRecord, rotation));
            const Vec4 position{static_cast<float>(at[0]), static_cast<float>(at[1]), static_cast<float>(at[2]), 0.0f};
            const Vec4 extent{size[0], size[1], size[2], 0.0f};

            ProbeFaceParams faces[kProbeFaces]{};
            const int32_t faceCount = ProbeShape_GetFaceCount(kind);
            for (int32_t j = 0; j < faceCount && j < kProbeFaces; ++j)
            {
                const auto* const values =
                    reinterpret_cast<const float*>(record + kProbeRecordFaces) + kProbeFaces * j;
                ProbeFaceParams& face = faces[j];
                face.flags = 0;
                face.unk04 = values[0];
                face.areaScale = values[1];
                face.dragCoefficient = values[2];
                Vec4 direction{values[3], values[4], values[5], 0.0f};
                const float length = std::sqrt(direction.x * direction.x + direction.y * direction.y +
                                               direction.z * direction.z);
                if (length <= 0.001f)
                {
                    direction = Vec4{};
                }
                else
                {
                    const float scale = 1.0f / length;
                    direction = Vec4{direction.x * scale, direction.y * scale, direction.z * scale, scale};
                }
                face.airLift = direction;
                face.waterLift = direction;
            }

            Matrix44 rotation{};
            hkRotation_setFromQuaternion(&rotation, &kBlockTurns[turn]);
            const auto underwaterWeight = Read<float>(record + kProbeRecordFloats);
            const auto unk28 = Read<float>(record + kProbeRecordFloats + sizeof(float));
            if (spheres || boxes)
                probe->AddSizedShape(static_cast<int16_t>(i), 0, &rotation, density, underwaterWeight, unk28, 2, faces, extent, position);
            else
                probe->AddShape(0, static_cast<int16_t>(i), kind, 0, &position, &rotation, density, underwaterWeight, unk28, faces, 0);
        }
        probe->LinkFaces();
    }
    Asset_Release(const_cast<uint32_t*>(asset));
}

// 0x822D6890. An object leaves the asset's list along with its last reference.
void HavokAsset_FreeUnusedObjects(HavokAsset* asset)
{
    auto* const objects = reinterpret_cast<Array*>(Caff_Pointer(asset->loadedObjects));
    const uint32_t count = Array_Count(objects);
    for (uint32_t i = 0; i < count; ++i)
    {
        auto* const object = *static_cast<HavokReferencedObject**>(Array_At(objects, i));
        if (object->referenceCount == 1)
            object->OnBeforeRelease();
    }
    for (uint32_t i = 0; i < Array_Count(objects);)
    {
        void* const element = Array_At(objects, i);
        auto* const object = *static_cast<HavokReferencedObject**>(element);
        if (object->referenceCount != 1)
        {
            ++i;
            continue;
        }
        HavokReferencedObject_RemoveReference(object);
        Array_RemoveElement(objects, element);
    }
}

// 0x8229EAC0
void avatar_DestroyPhysics(Entity* entity)
{
    if (entity->probe)
    {
        delete entity->probe;
        entity->probe = nullptr;
    }
    InlineArray_Free(&entity->waterContacts);
    delete entity->netTransformTimes;
    entity->netTransformTimes = nullptr;
    InlineArray_Free(&entity->unk4C0);
    InlineArray_Free(&entity->swings);
    CollisionInfo_Free(&entity->collisionInfo);
    for (auto* it = InlineArray_Begin<EntityBodyListener>(entity->bodyListeners); it < InlineArray_End<EntityBodyListener>(entity->bodyListeners);
         ++it)
    {
        if (it->listener)
            it->listener->Destroy(1);
    }
    InlineArray_Free(&entity->bodyListeners);

    for (MovingPart* part = entity->movingParts; part < entity->movingPartsEnd; ++part)
    {
        if (part->navigation)
        {
            if (part->navigation->navigation)
                Navigation_Free(part->navigation->navigation);
            Mem_Free(part->navigation);
            part->navigation = nullptr;
        }
        if (part->probe.probe)
        {
            delete part->probe.probe;
            part->probe.probe = nullptr;
        }
        CollisionInfo_Free(&part->collisionInfo);
    }
    InlineArray_Free(&entity->bodyPartList);
    InlineArray_Free(&entity->movingPartList);
    InlineArray_Free(&entity->unk76C);
    InlineArray_Free(&entity->unk780);
    InlineArray_Free(&entity->physicsSystemList);

    if (entity->rigidBody && HavokEntity_MotionType(entity->rigidBody) != kMotionCharacter)
        hkReferencedObject_removeReference(entity->rigidBody);
    entity->rigidBody = nullptr;
    delete entity->ragdollNode;
    if (EntityRagdoll* const bodies = entity->ragdoll)
    {
        if (bodies->bodies)
        {
            Mem_Free(bodies->bodies);
            bodies->bodies = nullptr;
        }
        constexpr int32_t kElementSize = sizeof(void*); // 4 on the Xbox
        constexpr int32_t kArrayMemoryClass = 23;
        if (bodies->innerChains.capacityAndFlags >= 0)
            hkThreadMemory_deallocateChunk(t_havokThreadMemory, bodies->innerChains.data,
                                           kElementSize * bodies->innerChains.capacityAndFlags, kArrayMemoryClass);
        Mem_Free(bodies);
    }
    if (RagdollDefinition* const ragdoll = entity->ragdollHolder)
    {
        if (ragdoll->asset)
        {
            HavokAsset_FreeUnusedObjects(ragdoll->asset);
            Asset_Release(ragdoll->asset);
            ragdoll->asset = nullptr;
        }
        Mem_Free(ragdoll->entries);
        Mem_Free(ragdoll);
    }
    if (entity->havokAsset)
    {
        Asset_Release(entity->havokAsset);
        entity->havokAsset = nullptr;
    }
}

// 0x822668A8
void SwingSound_Update(SwingSound* sound, Entity* entity, const Vec4* position, const Vec4* turn, float angle,
                       float min, float max)
{
    constexpr float kEnds = 0.1f; // also the slowest turn that sounds
    constexpr float kHitTurn = 0.2f;
    constexpr size_t kSwingCue = 64;
    constexpr size_t kHitCue = 68;
    constexpr int32_t kLooping = 4;

    const float speed = std::sqrt(turn->x * turn->x + turn->y * turn->y + turn->z * turn->z);
    const uint32_t* const workspace = &entity->world->audioWorkspace;
    if (speed >= kEnds)
    {
        if (!sound->isSwingPlaying)
        {
            AudioEmitter_PlayCue(workspace, &sound->swingEmitter, SoundCue(sound, kSwingCue), nullptr, kLooping, position,
                                 nullptr, 1.0f);
            sound->isSwingPlaying = 1;
        }
        SetSlider(&sound->swingEmitter, "swing_speed", Math_Remap(speed, kEnds, 2.5f, 0.0f, 100.0f));
        AudioEmitter_SetPosition(&sound->swingEmitter, position);
    }
    else if (sound->isSwingPlaying)
    {
        AudioEmitter_Release(&sound->swingEmitter, true, 0);
        sound->isSwingPlaying = 0;
    }

    if (sound->hitDelay != 0.0f)
        sound->hitDelay = std::max(sound->hitDelay - entity->frameTime, 0.0f);
    if (speed > kHitTurn && sound->hitDelay <= 0.0f)
    {
        const float low = min + kEnds;
        const float high = max - kEnds;
        if ((sound->lastAngle > low && angle < low) || (sound->lastAngle < high && angle > high))
        {
            const float force = Math_Remap(speed, kHitTurn, 38.0f, 0.0f, 10000.0f);
            if (!sound->isHitPlaying || force > sound->hitForce)
            {
                if (sound->isHitPlaying)
                {
                    sound->hitForce = 0.0f;
                    sound->isHitPlaying = 0;
                    AudioEmitter_Release(&sound->hitEmitter, true, 0);
                }
                AudioEmitter_PlayCue(workspace, &sound->hitEmitter, SoundCue(sound, kHitCue), nullptr, 0, position, nullptr,
                                     1.0f);
                SetSlider(&sound->hitEmitter, "impact_force", force);
                sound->hitDelay = 1.0f;
                sound->isHitPlaying = 1;
                sound->hitForce = force;
            }
        }
    }
    if (sound->isHitPlaying)
    {
        if (!AudioEmitter_IsPlaying(&sound->hitEmitter))
        {
            AudioEmitter_Release(&sound->hitEmitter, true, 0);
            sound->hitForce = 0.0f;
            sound->isHitPlaying = 0;
        }
        else
        {
            AudioEmitter_SetPosition(&sound->hitEmitter, position);
        }
    }
    sound->lastAngle = angle;
}
