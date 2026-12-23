#include "game/avatars_fx.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/math.h"
#include "core/memory.h"
#include "game/anim_layers.h"
#include "game/animation.h"
#include "game/audio_main.h"
#include "game/avatar_callouts.h"
#include "game/avatar_projectile.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_world_of_sport.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/player_camera.h"

using namespace avatars_misc;

namespace
{
constexpr AssetId kNone = 0; // dword_82108278
constexpr uint32_t kSeeThrough = 0x20; // of an entity's drawFlags

// Its shapes for the object grid: a kind, 48 and 1.
constexpr int32_t kSphereShape[3] = {1, 48, 1};
constexpr int32_t kBoxShape[3] = {2, 48, 1};

// An exploded part's states.
constexpr int32_t kPartStarted = 1;
constexpr int32_t kPartGoing = 2;

constexpr int32_t kCalloutEveryPart = 79;
constexpr int32_t kCalloutEnd = 269;

constexpr int32_t kNotCopiedSounds[2] = {4, 7};

constexpr uint32_t kSimpleHitsFilterInfo = 22;

void SetOpacity(Entity* entity, float opacity)
{
    entity->colour.w = opacity;
    entity->colourWeight = 1.0f;
    if (opacity < 1.0f)
        entity->drawFlags |= kSeeThrough;
    else
        entity->drawFlags &= ~kSeeThrough;
}
} // namespace

// 0x822EF6B8
void avatar_HandleMessage_wrapper(Object* object, void* message)
{
    avatar_HandleMessage(object, message);
    if (static_cast<const WorldMessage*>(message)->type == kObjMsgAvatarSceneInsert)
        AsEntity(object)->queryMask = 0;
}

// 0x823A5760
void EntityAvatarFxExplodeParts_util_823A5760(Entity* entity, Entity* source)
{
    projectile::SetPosition(entity, source->position);
    float angles[3];
    Common_util_82217FD0(source, angles);
    Common_util_82224670(entity, angles, 0);
    const Vec4 scale = {source->scaleX, source->scaleY, source->scaleZ, source->scaleW};
    Common_util_821B8AD0(entity, &scale, 0);
    if (entity->modelScale != source->modelScale)
    {
        entity->modelScale = source->modelScale;
        entity->hasTransform = 0;
    }

    avatar_SetModel(entity, &kNone, nullptr);
    const ModelInstance* const from = Model(source);
    ModelInstance* const model = ModelInstance_CreateFromAsset(from->asset, &from->assetId);
    model->objectValues = from->objectValues;
    entity->model = reinterpret_cast<void**>(model);
    SetOpacity(entity, source->colour.w);

    std::memcpy(entity->gridShapeBase, source->gridShapeBase, sizeof(entity->gridShapeBase));
    entity->capsuleBase = source->capsuleBase;
    entity->capsuleAxis = source->capsuleAxis;
    entity->capsuleRadius = source->capsuleRadius;
    std::memcpy(entity->unk274, source->unk274, sizeof(entity->unk274));
    entity->unk27C = source->unk27C;
    std::memcpy(entity->unk280, kSphereShape, sizeof(kSphereShape));
    entity->sphereCentre = source->sphereCentre;
    entity->sphereRadius = source->sphereRadius;
    std::memcpy(entity->unk2A4 + 0xC, kBoxShape, sizeof(kBoxShape));
    entity->localBoxMin = source->localBoxMin;
    entity->localBoxMax = source->localBoxMax;

    const AssetId callouts = source->calloutsId;
    if (callouts)
    {
        if (entity->callouts)
        {
            Asset_Release(entity->callouts);
            entity->callouts = nullptr;
        }
        entity->callouts = static_cast<AvatarCallout*>(Asset_Get(&callouts, 0));
        entity->calloutsId = callouts;
    }
}

// 0x822EF048
const ObjectClass* EntityAvatarFxAnimEmitter_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarFxAnimEmitter_GetSize;
        table.init = EntityAvatarFxAnimEmitter_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = avatar_HandleMessage_wrapper;
        table.step = EntityAvatarFxAnimEmitter_Slot5;
        return table;
    }();
    return &objectClass;
}

// 0x822EF030. The Xbox's own entity is 2800 bytes.
void EntityAvatarFxAnimEmitter_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarFxAnimEmitterParams);
}

// 0x822EF0D0
int32_t EntityAvatarFxAnimEmitter_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    const auto& own1C0 = *static_cast<const EntityAvatarFxAnimEmitterParams*>(params);
    if (!avatar_SetModel(entity, &own1C0.emitterModelId, nullptr))
        return 0;
    if (!Common_util_8229AFD0(entity, &own1C0.emitterAnimationId, nullptr))
        return 0;
    for (Entity_AC0FxAnimEmitter::Emitter& emitter : entity->fxAnimEmitter.emitters)
        emitter.emitterHandle = -1;
    return 1;
}

// 0x822EF140
void EntityAvatarFxAnimEmitter_Slot5(Entity* entity, GameWorld* world)
{
    const Entity_AC0FxAnimEmitter& own = entity->fxAnimEmitter;
    for (int32_t i = 0; i < own.emitterCount; ++i)
    {
        const Entity_AC0FxAnimEmitter::Emitter& entry = own.emitters[i];
        const uint16_t bone = static_cast<uint16_t>(entry.bone);
        Vec4 position;
        float angles[3];
        Common_util_82220750(entity, bone, &position);
        Common_util_822366E8(entity, bone, angles);
        ParticleEmitter* const emitter =
            entity->world->particles.tables[(entry.emitterHandle >> 8) & 0xFF]->entries[entry.emitterHandle & 0xFF];
        emitter->position = position;
        std::copy_n(angles, 3, emitter->angles);
    }
    avatar_Slot5(entity, world);
}

// 0x822EF220
const ObjectClass* EntityAvatarFxExplodeParts_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarFxExplodeParts_GetSize;
        table.init = EntityAvatarFxExplodeParts_Init;
        table.destroy = EntityAvatarFxExplodeParts_Destroy;
        table.handleMessage = EntityAvatarFxExplodeParts_HandleMessage;
        table.step = EntityAvatarFxExplodeParts_Slot5;
        return table;
    }();
    return &objectClass;
}

// 0x822EF208. The Xbox's own entity is 2800 bytes.
void EntityAvatarFxExplodeParts_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarFxExplodePartsParams);
}

// 0x822EF2A8
int32_t EntityAvatarFxExplodeParts_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0FxExplodeParts& own = entity->fxExplodeParts;
    const auto& own1C0 = *static_cast<const EntityAvatarFxExplodePartsParams*>(params);
    Entity* const source = reinterpret_cast<Entity*>(Caff_Pointer(own1C0.sourceEntityAddress));
    if (source)
        EntityAvatarFxExplodeParts_util_823A5760(entity, source);
    own.entity = entity;
    own.state = 0;
    own.unk10 = own1C0.unk1DC;
    own.fadeDelay = own1C0.fadeDelay;
    own.fadeTimeLeft = own1C0.fadeDuration;
    own.fadeTime = own1C0.fadeDuration;
    own.neverFades = own1C0.neverFades;
    own.startCallout = own1C0.startCallout;
    if (source)
        EntityAvatarFxExplodeParts_GetClass_callback_helper(entity, source);
    return 1;
}

// 0x822EF338
void EntityAvatarFxExplodeParts_Destroy(Object* object)
{
    Entity_AC0FxExplodeParts& own = AsEntity(object)->fxExplodeParts;
    if (own.ownedBlock)
    {
        Mem_Free(own.ownedBlock);
        own.ownedBlock = nullptr;
    }
}

// 0x822EF378
void EntityAvatarFxExplodeParts_Slot5(Entity* entity, GameWorld* world)
{
    Entity_AC0FxExplodeParts& own = entity->fxExplodeParts;
    avatar_Slot5(entity, world);
    if (own.state == kPartStarted)
    {
        own.state = kPartGoing;
    }
    else if (own.state == kPartGoing)
    {
        EntityAvatarFxExplodeParts_GetClass_callback_helper_823A5A60(&own);
        EntityAvatarFxExplodeParts_GetClass_callback_helper_823A5980(&own);
    }
}

// 0x822EF3E0
void EntityAvatarFxExplodeParts_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    avatar_HandleMessage(object, message);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgAvatarSceneInsert)
    {
        entity->queryMask = 0;
    }
    else if (type == kObjMsgSceneBegin)
    {
        Common_util_82223698(entity, kCalloutEveryPart, nullptr);
        const int32_t callout = entity->fxExplodeParts.startCallout;
        if (callout > 0 && callout < kCalloutEnd)
            Common_util_82223698(entity, callout, nullptr);
    }
}

// 0x822BAA88
void EntityAvatarFxExplodeParts_GetClass_callback_helper(Entity* entity, Entity* source)
{
    const GameWorld* const world = source->world;
    for (int32_t i = 0; i < 9; ++i)
    {
        if (i == kNotCopiedSounds[0] || i == kNotCopiedSounds[1])
            continue;
        AudioEmitterHandle* const from = &source->soundSlots[i].handle;
        AudioEmitterHandle* const to = &entity->soundSlots[i].handle;
        if (!AudioEmitter_IsPlaying(from))
            continue;
        if (AudioEmitter_IsPlaying(to))
            Common_util_8239F790(to, true, 0);
        if (entity->removalLink.prev)
            continue;
        int32_t index = 0;
        EntityAvatarFxExplodeParts_GetClass_callback_helper_82B48908(from->emitter, nullptr, &index);
        to->emitter = from->emitter;
        EntityAvatarFxExplodeParts_GetClass_callback_helper_82B48BA0(from->emitter, entity, index, world->audioWorkspace);
        Common_util_8239F790(from, false, 0);
    }
    entity->soundVolume = source->soundVolume;
}

// 0x823A5980
void EntityAvatarFxExplodeParts_GetClass_callback_helper_823A5980(Entity_AC0FxExplodeParts* own)
{
    const float gone = own->fadeDelay > 0.0f ? 0.0f : Math_Remap(own->fadeTimeLeft, own->fadeTime, 0.0f, 0.0f, 1.0f);
    if (gone > 0.0f)
        SetOpacity(own->entity, static_cast<float>(std::clamp(255 - static_cast<int32_t>(gone * 255.0f), 0, 255)));
}

// 0x823A5A60
int32_t EntityAvatarFxExplodeParts_GetClass_callback_helper_823A5A60(Entity_AC0FxExplodeParts* own)
{
    Entity* const entity = own->entity;
    if (own->fadeDelay > 0.0f || own->neverFades)
    {
        if (!own->neverFades)
            own->fadeDelay = std::max(own->fadeDelay - entity->frameTime, 0.0f);
    }
    else if (own->fadeTimeLeft != 0.0f)
    {
        own->fadeTimeLeft = std::max(own->fadeTimeLeft - entity->frameTime, 0.0f);
        if (own->fadeTimeLeft == 0.0f)
        {
            Common_util_82384340(entity, 0);
            return 1;
        }
    }
    return 0;
}

// 0x822EF480
const ObjectClass* EntityAvatarFxMotionBlur_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarFxMotionBlur_GetSize;
        table.init = EntityAvatarFxMotionBlur_Init;
        table.destroy = EntityAvatarFxMotionBlur_Destroy;
        table.handleMessage = avatar_HandleMessage_wrapper;
        table.step = EntityAvatarFxMotionBlur_Slot5;
        return table;
    }();
    return &objectClass;
}

// 0x822EF468. The Xbox's own entity is 2816 bytes.
void EntityAvatarFxMotionBlur_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarFxMotionBlurParams);
}

// 0x822EF508
int32_t EntityAvatarFxMotionBlur_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0FxMotionBlur& own = entity->fxMotionBlur;
    const auto& own1C0 = *static_cast<const EntityAvatarFxMotionBlurParams*>(params);
    own.duration = own1C0.duration;
    own.timeLeft = own1C0.duration;
    own.startOpacity = own1C0.startOpacity;
    own.opacity = own1C0.startOpacity;
    own.unk34 = own1C0.unk1DC;
    EntityAvatarFxExplodeParts_util_823A5760(entity, reinterpret_cast<Entity*>(Caff_Pointer(own1C0.sourceEntityAddress)));
    own.scale = {entity->scaleX, entity->scaleY, entity->scaleZ, entity->scaleW};
    own.targetScale = own1C0.targetScale;
    entity->keepsGridBox = 1;
    return 1;
}

// 0x822EF598
void EntityAvatarFxMotionBlur_Destroy(Object* object)
{
    if (void* const asset = AsEntity(object)->fxMotionBlur.heldAsset)
        Asset_Release(asset);
}

// 0x822EF5B0
void EntityAvatarFxMotionBlur_Slot5(Entity* entity, GameWorld* world)
{
    Entity_AC0FxMotionBlur& own = entity->fxMotionBlur;
    if (own.timeLeft != 0.0f)
    {
        own.timeLeft = std::max(own.timeLeft - entity->frameTime, 0.0f);
        if (own.timeLeft == 0.0f)
            Common_util_82384340(entity, 0);
    }
    const float left = own.timeLeft / own.duration;
    const float ease = Math_EaseInOutSine(left);
    own.scale = Vec4_AddScaled(own.scale, Vec4_Sub(own.targetScale, own.scale), 1.0f - left);
    own.opacity = static_cast<int32_t>(ease * static_cast<float>(own.startOpacity));
    const Vec4 scale = own.scale;
    Common_util_821B8AD0(entity, &scale, 0);
    avatar_Slot5(entity, world);
}

// 0x822EF7B8
const ObjectClass* EntityAvatarMiscAnimDelete_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarMiscAnimDelete_callback;
        table.init = EntityAvatarMiscAnimDelete_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = avatar_HandleMessage_wrapper;
        table.step = EntityAvatarMiscAnimDelete_Slot5;
        return table;
    }();
    return &objectClass;
}

// 0x822EF840
int32_t EntityAvatarMiscAnimDelete_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    const auto& own1C0 = *static_cast<const EntityAvatarMiscAnimDeleteParams*>(params);
    Common_util_8229B1C8(entity, 0, 1);
    Common_util_822084C8(entity, 0, own1C0.animStart);
    Actor_SetAnimSlotSpeed(entity, 0, std::fabs(own1C0.animSpeed));
    Avatar_SetAnimLayerDirection(entity, 0, own1C0.animSpeed < 0.0f);
    entity->miscAnimDelete.blurDuration = own1C0.blurDuration;
    return 1;
}

// 0x822EF8D8
void EntityAvatarMiscAnimDelete_Slot5(Entity* entity, GameWorld* world)
{
    avatar_Slot5(entity, world);
    const Animation* const animation = entity->animSlots ? entity->animSlots->slots[0]->animation : nullptr;
    if (animation && !Animation_IsFinished(animation))
        return;

    const float blur = entity->miscAnimDelete.blurDuration;
    if (blur > 0.0f)
    {
        EntityAvatarFxMotionBlurParams params;
        EntityAvatarMiscAnimDelete_util(&params, entity, blur);
        params.startOpacity = static_cast<uint8_t>(static_cast<int64_t>(entity->colour.w));
        params.unk1DC = 0;
        Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(&params)), &params, nullptr);
    }
    Common_util_82384340(entity, 0);
}

// 0x822EF9A8
const ObjectClass* EntityAvatarSimpleHits_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = avatar_GetSize;
        table.init = ObjectClass_ReturnOne;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarSimpleHits_HandleMessage;
        return table;
    }();
    return &objectClass;
}

// 0x822EFA38
void EntityAvatarSimpleHits_HandleMessage(Object* object, void* message)
{
    if (static_cast<const WorldMessage*>(message)->type == kObjMsgAvatarSceneInsertHavok)
    {
        void* const body = AsEntity(object)->rigidBody;
        HavokEntity_SetFilterInfo(body, kSimpleHitsFilterInfo);
        hkpWorld_UpdateCollisionFilterOnEntity(HavokEntity_World(body), body, 0, 1);
    }
    avatar_HandleMessage(object, message);
}
