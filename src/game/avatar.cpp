#include "game/avatar.h"

#include <algorithm>
#include <cstring>

#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/jobs.h"
#include "core/memory.h"
#include "game/actor_mind.h"
#include "game/anim_layers.h"
#include "game/anim_player.h"
#include "game/animation.h"
#include "game/asset_handlers.h"
#include "game/audio_main.h"
#include "game/avatar_callouts.h"
#include "game/avatar_navigation.h"
#include "game/avatar_net_object.h"
#include "game/avatar_physics.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/object_grid.h"
#include "game/replay_avatars.h"
#include "game/replay_events.h"
#include "game/scene_control_common.h"
#include "game/script_conditions.h"
#include "game/worlds.h"

namespace
{
constexpr int kModelSizeSlot = 5;    // ModelChunks 0x14
constexpr int kModelSphereSlot = 10; // ModelChunks 0x28
constexpr int kModelChunk19Slot = 19; // ModelChunks 0x4C
constexpr int32_t kRandomVariant = 4; // a params' modelVariant for a random value from 0 to 3
constexpr uint8_t kModelValue = 15;
constexpr uint32_t kNavigationActor = 3;
constexpr uint32_t kNavigationNone = 4;

// 0x82110D00: the bone each of an avatar's nine sounds follows, or -1, and the sound's two bytes.
struct SoundPoint
{
    int32_t bone; // 0x00
    uint8_t unk04;
    uint8_t unk05;
};
constexpr SoundPoint kSoundPoints[9] = {{-1, 0, 0}, {4, 1, 1},  {-1, 0, 0}, {-1, 0, 0}, {-1, 1, 1}, // 0x82110D00
                                        {-1, 0, 0}, {4, 1, 1}, {-1, 1, 1}, {-1, 1, 1}};

const ModelInstance* Model(const Entity* entity)
{
    return reinterpret_cast<const ModelInstance*>(entity->model);
}

const uint8_t* ModelChunkAt(const Entity* entity, int slot)
{
    const ModelInstance* const model = Model(entity);
    if (!model || !model->asset)
        return nullptr;
    return static_cast<const uint8_t*>(
        reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts))->chunks[slot]);
}

template <typename T>
T Read(const uint8_t* p)
{
    T value;
    std::memcpy(&value, p, sizeof(value));
    return value;
}

Vec4 ReadVec3(const uint8_t* p)
{
    return Vec4{Read<float>(p), Read<float>(p + 4), Read<float>(p + 8), 0.0f};
}

bool IsTypeOrDerived(int32_t type, int32_t wanted)
{
    for (; type; type = ObjectType_Parent(type))
        if (type == wanted)
            return true;
    return false;
}

Navigation* NewNavigation(Entity* entity, uint32_t kind)
{
    auto* const navigation = static_cast<Navigation*>(Mem_AllocZeroed(sizeof(Navigation)));
    navigation->entity = entity;
    auto* const holder = static_cast<NavigationHolder*>(Mem_AllocZeroed(sizeof(NavigationHolder)));
    if (kind == kNavigationActor)
    {
        holder->walk = static_cast<NavigationWalk*>(Mem_AllocZeroed(sizeof(NavigationWalk)));
        holder->walk->stepReachSquared = 250000;
    }
    holder->kind = static_cast<int32_t>(kind);
    navigation->agentRetryDelay = 1.0f;
    navigation->holder = holder;
    navigation->findQueryIndex = -1;
    navigation->stepQueryIndex = -1;
    return navigation;
}
} // namespace

// 0x8229D210
const AvatarClass* Avatar_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        return table;
    }();
    return &objectClass;
}

// 0x8229D258
void avatar_InitClass(AvatarClass* objectClass)
{
    objectClass->getSize = avatar_GetSize;
    objectClass->init = avatar_Init;
    objectClass->destroy = avatar_Destroy;
    objectClass->handleMessage = avatar_HandleMessage;
    objectClass->createNetObject = avatar_CreateNetObject;
    objectClass->step = avatar_Step;
    objectClass->stepAfterPhysics = avatar_StepAfterPhysics;
    objectClass->castRay = avatar_CastRay;
    objectClass->castRayAll = avatar_CastRayAll;
    objectClass->castSphere = avatar_CastSphere;
    objectClass->castSphereAll = avatar_CastSphereAll;
    objectClass->overlapSphere = avatar_OverlapSphere;
    objectClass->addToDrawList = avatar_AddToDrawList;
}

// 0x822EF990
void avatar_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(AvatarParams);
}

// 0x8229D300
MultiplayerObject* avatar_CreateNetObject(MultiplayerSession* party)
{
    return AvatarNetObj_New(party);
}

// 0x822B0420
int32_t avatar_Init(Object* object, const ObjCreateParams* createParams)
{
    auto* const entity = reinterpret_cast<Entity*>(object);
    const auto* const params = static_cast<const AvatarParams*>(createParams);
    auto* const world = reinterpret_cast<GameWorld*>(Caff_Pointer(params->worldAddress));

    const Vec4 position{params->position[0], params->position[1], params->position[2], 0.0f};
    if (Entity_GetParentKind(entity))
    {
        const Matrix44& inverse = entity->attachment->inverseParentFrame;
        const Vec4 turned = Vec3_TransformNormal(position, inverse);
        entity->translation = Vec4{turned.x + inverse.r[3].x, turned.y + inverse.r[3].y, turned.z + inverse.r[3].z,
                             turned.w + inverse.r[3].w};
    }
    else
    {
        entity->translation = position;
    }
    entity->hasTransform = 0;
    entity->wantedPosition = entity->translation;
    Entity_SetAngles(entity, params->anglesAndScale, 1);
    Entity_SetScale(entity, params->anglesAndScale[3], 0);
    entity->hasTransform = 0;
    entity->timeScale = 1.0f;
    entity->modelScale = params->modelScale;
    entity->modelVariant = params->modelVariant;
    if (params->modelId)
        avatar_SetModel(entity, &params->modelId, world);
    entity->environmentIndex = -1;
    if (entity->model)
    {
        const uint32_t tint = kAvatarTints[params->tintIndex];
        RenderGraphInstance_SetTint(Model(entity)->renderGraph, 0, static_cast<float>(tint >> 24) / 255.0f,
                                    static_cast<float>((tint >> 16) & 0xFF) / 255.0f,
                                    static_cast<float>((tint >> 8) & 0xFF) / 255.0f);
        entity->tintIndex = params->tintIndex;
    }
    avatar_InitBoundsFromModel(entity);
    avatar_InitPhysics(entity, params);
    avatar_InitAnimSet(entity, params);
    if (params->animationId && !avatar_PlayLoopedAnim(entity, &params->animationId, &params->animationEventsId))
        avatar_DestroyAnimation(entity);
    Entity_SetUsesRootMotion(entity, 1);
    avatar_InitQueryMask(entity);

    for (int i = 0; i < 9; ++i)
    {
        const SoundPoint& point = kSoundPoints[i];
        EntitySound& sound = entity->soundSlots[i];
        sound.handle = AudioEmitterHandle{nullptr, 0xFFFFFFFF, -1};
        sound.unk0C = point.unk04;
        sound.unk0D = point.unk05;
        sound.bone = point.bone == -1
                          ? uint16_t{0xFFFF}
                          : static_cast<uint16_t>(Entity_GetSkeletonBoneIndex(entity, static_cast<int16_t>(point.bone)));
    }
    entity->soundVolume = 1.0f;
    avatar_InitTintAndModelFlags(entity);
    if (entity->attachment && entity->attachment->attachMode)
        Entity_UpdateParentFrame(entity);

    entity->padIndex = -1;
    if (entity->callouts)
    {
        Asset_Release(entity->callouts);
        entity->callouts = nullptr;
    }
    entity->callouts = static_cast<AvatarCallout*>(Asset_Get(&params->calloutsId, 0));
    entity->calloutsId = params->calloutsId;
    entity->elementId = params->elementId;
    entity->linkedElementId = params->linkedElementId;
    InlineArray_Init(&entity->attachedEffects, sizeof(AvatarAttachedFx), 0, 0);
    if (params->attachedFxId)
        if (AvatarAttachedFx* const fx = avatar_AddAttachedFxEntry(entity, &entity->attachedEffects, &params->attachedFxId, 0, 3))
            fx->bone = static_cast<int16_t>(params->attachedFxBone);
    ObjectGridEntry_Init(&entity->gridEntry, entity);
    entity->gridEntry.typeBits |= 1;
    if (params->navigationKind != kNavigationNone)
        entity->navigation = NewNavigation(entity, params->navigationKind);

    entity->gameRef = params->gameRef;
    entity->leavingGameRef = params->staysAfterGame ? 0 : static_cast<int32_t>(params->gameRef);
    entity->scoreContribution = params->scoreContribution;
    entity->onlineOwner = nullptr;
    if (entity->targetBox)
        entity->targetBox->allegiance = 1;
    entity->targetKind = 1;
    AppendWorldLink(&world->arrivingObjects, &entity->insertLink);
    Entity_UpdateTransform(entity);

    if (LevelScript* const script = Level_CurrentScript();
        script && script->keepsHandles && !script->isReplay && !params->skipsScriptHandle)
    {
        constexpr int32_t kPooledType = 77;
        const int32_t pool = IsTypeOrDerived(entity->type, kPooledType) ? 22 : avatar_GetScriptHandlePool(entity);
        ScriptHandle* const handle = ScriptHandles_Add(&script->handles, entity, 0, pool);
        ScriptHandleKind_Init(handle->kindId, handle, entity, params);
    }
    entity->usableOnline = params->usableOnline;
    entity->ownerOnlyOnline = params->ownerOnlyOnline;
    return 1;
}

// 0x822B0900
void avatar_Destroy(Object* object)
{
    auto* const entity = reinterpret_cast<Entity*>(object);
    Replay_UnregisterAvatar(nullptr, entity);
    ReplayObjects_RemoveForAvatar(nullptr, entity);
    if (entity->attachment)
    {
        Mem_Free(entity->attachment);
        entity->attachment = nullptr;
    }
    UnlinkWorldLink(&entity->insertLink);
    UnlinkWorldLink(&entity->removalLink);
    TreeNode_RemovePromoteChildren(&entity->node);
    if (entity->navigation)
    {
        Navigation_Free(entity->navigation);
        entity->navigation = nullptr;
    }
    if (entity->callouts)
    {
        Asset_Release(entity->callouts);
        entity->callouts = nullptr;
    }
    entity->calloutsId = 0;
    if (entity->unkA84)
    {
        Mem_Free(entity->unkA84);
        entity->unkA84 = nullptr;
    }
    entity->queryMask = 0;
    if (entity->animSet)
    {
        if (entity->holdsAnimSet)
            Asset_Release(entity->animSet);
        entity->animSet = nullptr;
    }
    avatar_DestroyAnimation(entity);
    constexpr AssetId kNone = 0; // dword_82108278
    avatar_SetModel(entity, &kNone, nullptr);
    Audio_StopEntitySounds(entity);
    InlineArray_Free(&entity->attachedEffects);
    avatar_DestroyPhysics(entity);
}

// 0x822B0BC8
bool avatar_SetModel(Entity* entity, const AssetId* id, GameWorld* world)
{
    if (entity->model)
    {
        DelayedRelease_Free(reinterpret_cast<ModelInstance*>(entity->model));
        entity->model = nullptr;
    }
    if (!id || !*id)
        return true;
    entity->model = reinterpret_cast<void**>(ModelInstance_Create(id, 0, nullptr, world));
    int32_t value = entity->modelVariant;
    if (value == kRandomVariant)
        value = static_cast<int32_t>(scene_control::Random() * 4.0f);
    Entity_SetModelValue(entity, kModelValue, static_cast<uint8_t>(value), false);
    return entity->model != nullptr;
}

// 0x8229E100
void avatar_InitBoundsFromModel(Entity* entity)
{
    if (const uint8_t* const sizes = ModelChunkAt(entity, kModelSizeSlot))
    {
        entity->sphereCentre = ReadVec3(sizes + 0x04);
        entity->sphereRadius = Read<float>(sizes + 0x10);
        entity->capsuleBase = ReadVec3(sizes + 0x14);
        entity->capsuleAxis = Vec4{0.0f, Read<float>(sizes + 0x20), 0.0f, 0.0f};
        entity->capsuleRadius = Read<float>(sizes + 0x24);
        entity->localBoxMin = ReadVec3(sizes + 0x28);
        entity->localBoxMax = ReadVec3(sizes + 0x34);
    }
    entity->radiusScale = 1.0f;
}

// 0x8229D350
void avatar_InitTintAndModelFlags(Entity* entity)
{
    entity->colour = Vec4{1.0f, 1.0f, 1.0f, 1.0f};
    entity->isVisible = -1;
    entity->colourWeight = 0.0f;
    if (const ModelInstance* const model = Model(entity))
    {
        if (model->asset)
        {
            if (model->asset->modelFlags & 2)
                entity->drawFlags |= 0x80;
            if (model->asset->modelFlags & 4)
                entity->drawFlags |= 0x400000;
            const uint8_t* const chunk = ModelChunkAt(entity, kModelChunk19Slot);
            if (chunk && Read<int32_t>(chunk))
                entity->drawFlags |= 0x80000;
        }
        if (model->attachmentCount > 0)
            entity->drawFlags |= 0x20000;
    }
    entity->pulseTimeLeft = 0.0f;
}

// 0x822AFD90
void avatar_InitQueryMask(Entity* entity)
{
    if (const uint8_t* const spheres = ModelChunkAt(entity, kModelSphereSlot))
    {
        const int32_t count = Read<int32_t>(spheres);
        const uint8_t* entry = spheres + 8;
        for (int32_t i = 0; i < count && entry; ++i)
        {
            entity->queryMask |= Read<int32_t>(entry + 4);
            entry = entry[1] ? entry + entry[1] : nullptr;
        }
    }
    entity->usesLayerSix = 0;
}

// 0x825271C0
int32_t avatar_GetScriptHandlePool(const Entity* entity)
{
    static constexpr int32_t kPools[][2] = {{42, 11}, {267, 4}, {5, 17}, {4, 5}, {129, 18}};
    for (const auto& pool : kPools)
        if (IsTypeOrDerived(entity->type, pool[0]))
            return pool[1];
    return 3;
}

// 0x8229BD00. Its slots go up to the highest an animation names; some tags get at least two, and tag 9 four.
void avatar_InitAnimSet(Entity* entity, const AvatarParams* params)
{
    if (!params->animSetId)
        return;
    if (entity->animSet)
    {
        if (entity->holdsAnimSet)
            Asset_Release(entity->animSet);
        entity->animSet = nullptr;
    }
    entity->animSet = static_cast<EntityAnimSet*>(Asset_Get(&params->animSetId, 0));
    entity->holdsAnimSet = 1;
    if (!entity->animSet)
        return;
    int32_t highest = 0;
    for (int32_t i = 0; i < static_cast<int32_t>(entity->animSet->count); ++i)
        highest = std::max(highest, static_cast<int32_t>(entity->animSet->entries[i].slot));
    const int32_t tag = entity->tag;
    const bool plain = tag > 147 ? tag < 149 || (tag > 155 && (tag <= 159 || (tag > 161 && tag != 170)))
                                 : tag < 145 && (tag < 9 || (tag > 13 && tag != 17 && (tag <= 132 || tag > 143)));
    if (!plain)
        highest = std::max(highest, tag == 9 ? 3 : 1);
    Entity_GetOrCreateAnimSlots(entity, highest + 1);
}

// 0x8229AF28
void avatar_DestroyAnimation(Entity* entity)
{
    if (entity->animPlayer)
    {
        delete entity->animPlayer;
        entity->animPlayer = nullptr;
    }
    if (entity->animSlots)
    {
        delete entity->animSlots;
        entity->animSlots = nullptr;
    }
    if (entity->world && entity->model)
        if (void* const bones = Model(entity)->boneSlots[entity->world->frameIndex])
            DynamicBuffer_Reset(static_cast<EntityBones*>(bones));
}

// 0x8229AFD0
int32_t avatar_PlayLoopedAnim(Entity* entity, const AssetId* animation, const AssetId* events)
{
    AnimMixParams params;
    params.blendType = 32;
    params.layerFade = 0.2f;
    params.endMode = 64;
    params.playFade = 0.2f;
    params.eventsId = events ? *events : 0;
    return avatar_PlayAnimInSlot(entity, 0, &params, animation);
}
