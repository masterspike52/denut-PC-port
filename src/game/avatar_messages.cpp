#include "game/avatar_messages.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/caff.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/memory.h"
#include "game/activation_table.h"
#include "game/actor_body.h"
#include "game/actor_mind.h"
#include "game/actuator.h"
#include "game/anim_layers.h"
#include "game/anim_player.h"
#include "game/asset_handlers.h"
#include "game/audio.h"
#include "game/avatar.h"
#include "game/avatar_bodies.h"
#include "game/avatar_callouts.h"
#include "game/avatar_navigation.h"
#include "game/avatar_physics.h"
#include "game/break_off_parts.h"
#include "game/camera.h"
#include "game/collision_attach.h"
#include "game/collision_info.h"
#include "game/collision_listener.h"
#include "game/cutscene.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/input.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/model_textures.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/object_grid.h"
#include "game/physics_system.h"
#include "game/post_process.h"
#include "game/replay_avatars.h"
#include "game/scene_control_common.h"
#include "game/script_conditions.h"
#include "game/state_attack.h"
#include "game/state_common.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/world_effects_texture.h"
#include "libraries/havok.h"

using actor_state::StateAnimationEventMessage;

namespace
{
constexpr int32_t kMsgAvatarSetAnim = 15;
constexpr int32_t kMsgAvatarSetPos = 16;
constexpr int32_t kMsgAvatarSetRot = 17;
constexpr int32_t kMsgAvatarHitLevelBoundary = 41;
constexpr int32_t kMsgAvatarPhysicalListRemove = 50;
constexpr int32_t kMsgAvatarPhysicalListReturn = 51;
constexpr int32_t kMsgAvatarPhysicalListReturnDefault = 52;
constexpr int32_t kMsgAvatarRequestCameraCylinder = 54;
constexpr int32_t kMsgAvatarSetEnclosedArea = 59;
constexpr int32_t kMsgAvatarVisibleListRemove = 65;
constexpr int32_t kMsgAvatarVisibleListReturn = 66;
constexpr int32_t kMsgSceneMoveToPositionHavok = 129;
constexpr int32_t kMsgObjectGetScale = 150;
constexpr int32_t kMsgObjectGetIndicatorOverrideData = 157;
constexpr int32_t kMsgBanjoChallengeStart = 247;
constexpr int32_t kMsgBanjoChallengeFullyInitialised = 249;

constexpr Vec4 kZero{0.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kIdentityRotation{0.0f, 0.0f, 0.0f, 1.0f};
constexpr float kStillUnits = 2e-7f; // flt_82109B24
constexpr int32_t kCalloutSceneInsert = 0xC1;
constexpr uint32_t kGraphAmbientSet = 0x40000000;
constexpr uint32_t kPropertyBreakable = 0x2002;
constexpr uint32_t kPropertyPhysicsEntry = 0x201E;
constexpr int32_t kMoppShape = 11;
constexpr int32_t kPlayerQueueFlags = 0x12;

// ParticleSpawnParams::flags's flags.
constexpr uint32_t kSpawnPosition = 1;
constexpr uint32_t kSpawnAngles = 4;
constexpr uint32_t kSpawnAttach = 8;
constexpr uint32_t kSpawnScale = 0x40;
constexpr uint32_t kEmitterFlagEndWhenDone = 8; // ParticleEmitter::flags
// ParticleSpawnAttach::mode.
constexpr uint32_t kAttachKinds = 0;
constexpr uint32_t kAttachNode = 1;
constexpr uint32_t kAttachBone = 2;

struct MessageWord : WorldMessage // the ones with one word, 8 bytes on the Xbox
{
    int32_t value;
};
struct MessageFloat : WorldMessage // likewise
{
    float scale; // 0x04
};
struct MessageEntity : WorldMessage // objMsgId_Scene_MoveToPositionHavok, 8 bytes on the Xbox
{
    Entity* entity; // 0x04
};
struct MessageEnclosedPoint : WorldMessage // objMsgId_Avatar_InEnclosedAccessPoint, 12 bytes on the Xbox
{
    EnclosedArea* enclosedArea;   // 0x04
    EnclosedAreaBox* accessPoint; // 0x08
};
struct MessageCameraCylinder : WorldMessage // objMsgId_Avatar_RequestCameraCylinder, 12 bytes on the Xbox
{
    int32_t handled;       // 0x04, the answer
    TargetShape* cylinder; // 0x08, filled in
};
struct MessageGlow : WorldMessage // objMsgId_Avatar_SetGlow, 28 bytes on the Xbox
{
    uint32_t colour; // 0x04, the colour
    int32_t isOn;    // 0x08, on or off
    int32_t pulses;  // 0x0C, set to pulse
    float seconds;   // 0x10, the seconds
    int32_t once;    // 0x14, set for once
    float strength;  // 0x18, how strong
};
struct MessageIndicatorOverride : WorldMessage // objMsgId_Object_GetIndicatorOverrideData, 20 bytes on the Xbox
{
    int32_t canShow; // 0x04, whether the hologram may show
    Entity* entity;  // 0x08, the object it shows
    AssetId model;   // 0x0C, its model
    float arrowRange; // 0x10, replaces the indicator's when not negative
};
struct MessageVelocity : WorldMessage // objMsgId_Object_GetVelocity, 32 bytes on the Xbox
{
    Vec4 velocity; // 0x10
};

// An event's payload field, by its offset from the event's start.
template <typename T>
T EventValue(const AnimMixEvent* event, size_t offset)
{
    T value;
    std::memcpy(&value, reinterpret_cast<const uint8_t*>(event) + offset, sizeof(value));
    return value;
}
const AssetId* EventAsset(const AnimMixEvent* event, size_t offset)
{
    return reinterpret_cast<const AssetId*>(reinterpret_cast<const uint8_t*>(event) + offset);
}
const char* EventText(const AnimMixEvent* event, size_t offset)
{
    return reinterpret_cast<const char*>(event) + offset;
}

ModelInstance* Model(const Entity* entity)
{
    return reinterpret_cast<ModelInstance*>(entity->model);
}

AudioEmitterHandle* SlotSound(Entity* entity, int32_t slot)
{
    return &entity->soundSlots[slot].handle;
}

Vec4 TransformPoint(const Vec4& v, const Matrix44& m)
{
    return Vec4{v.x * m.r[0].x + v.y * m.r[1].x + v.z * m.r[2].x + m.r[3].x,
                v.x * m.r[0].y + v.y * m.r[1].y + v.z * m.r[2].y + m.r[3].y,
                v.x * m.r[0].z + v.y * m.r[1].z + v.z * m.r[2].z + m.r[3].z,
                v.x * m.r[0].w + v.y * m.r[1].w + v.z * m.r[2].w + m.r[3].w};
}

// The node goes last among the parent's children.
void AppendChild(EntityNode* parent, EntityNode* node)
{
    EntityNode* last = parent->firstChild;
    if (!last)
    {
        parent->firstChild = node;
        node->parent = parent;
        return;
    }
    while (last->nextSibling)
        last = last->nextSibling;
    last->nextSibling = node;
    node->parent = last->parent;
}

// Whether a replay has the entity do without its own physics parts.
bool SkipsPhysicsParts(const Entity* entity)
{
    const LevelScript* const script = Level_CurrentScript();
    return script && script->isReplay && !(entity->bodyFlags & 8);
}

// The point the entity is taken to be at when its middle is asked for: 0x250 raised by half its height.
Vec4 MiddlePoint(const Entity* entity)
{
    Vec4 point = entity->capsuleBase;
    point.y += entity->capsuleHeight * 0.5f;
    point = TransformPoint(point, entity->transform);
    point.y += entity->modelScale * entity->capsuleHeight * entity->scaleZ * 0.5f;
    return point;
}

float EventScale(const Entity* entity, const AnimMixEvent* event, size_t offset)
{
    return EventValue<int32_t>(event, offset) ? entity->modelScale * entity->scaleX : entity->scaleZ;
}

void PlayEventCue(Entity* entity, const AnimMixEvent* event, size_t slot, size_t cue)
{
    avatar_PlaySlotSound(entity, EventValue<int32_t>(event, slot), EventAsset(event, cue), nullptr, nullptr, 0);
}

// The model's effects by the name: a value to each, and how strong when that isn't 1; or off without a value.
void SetNamedEffects(Entity* entity, const char* name, const float* strength)
{
    constexpr int32_t kParamOff = 0;
    constexpr int32_t kParamRestart = 5;
    constexpr int32_t kParamStrength = 0x14;
    ModelInstance* const model = Model(entity);
    for (Effect* effect = LocatorList_FindByName(&model->effects, name); effect;
         effect = LocatorList_FindNextByName(&model->effects, name, effect))
    {
        if (!strength)
        {
            effect->instance->SetParameter(kParamOff, 0);
            continue;
        }
        effect->instance->SetParameter(kParamRestart, 0);
        if (*strength != 1.0f)
        {
            uint32_t bits;
            std::memcpy(&bits, strength, sizeof(bits));
            effect->instance->SetParameter(kParamStrength, bits);
        }
    }
}

// Events 0xC, 0x11, 0x22 and 0x23: particles attached as set in g_particleSpawnAttach, and a sound.
void SpawnAttachedParticles(Entity* entity, const AnimMixEvent* event)
{
    ParticleSpawnParams* const params = avatar_FillAttachedSpawnParams(
        entity, &g_particleSpawnAttach, EventValue<int32_t>(event, 0x1C), EventValue<int32_t>(event, 0x20));
    if (ParticleManager_SpawnFromAsset(&entity->world->particles, EventAsset(event, 0x10), params) != -1)
    {
        const float time = EventValue<int32_t>(event, 0x18)
                               ? (event->endTime - event->startTime) * Actor_GetAnimSlotDuration(entity, 0)
                               : -2.0f;
        World_EndLastEmitterWhenDone(entity->world, time);
    }
    if (*EventAsset(event, 0x2C))
        PlayEventCue(entity, event, 0x28, 0x2C);
}

// Event 0x25: a rumble from where it stands.
void PlayRumble(Entity* entity, const AnimMixEvent* event)
{
    constexpr uint32_t kAllPads = 0xFFFFFFFF;
    const GameWorld* const world = entity->world;
    if (world->holds.holdCounts[1] || world->holds.releaseTimers[1] > 0.0f)
        return;
    const AssetId* const asset = EventAsset(event, 0x10);
    const float scale = EventScale(entity, event, 0x14);
    if (!*asset)
        return;
    uint32_t pad = kAllPads;
    if (EventValue<int32_t>(event, 0x18))
    {
        if (entity->padIndex == -1)
            return;
        pad = static_cast<uint32_t>(entity->padIndex);
    }
    if (entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0)
        RumbleEffects_Play(asset, &entity->position, scale, pad);
}

// Event 0x31: the texture at a node of its model, and the screen's fade.
void ShowNodeTexture(Entity* entity, const AnimMixEvent* event)
{
    const ModelNode* const node = avatar_FindModelNodeById(entity, EventValue<uint16_t>(event, 0x14));
    if (!node)
        return;
    GameWorld* const world = entity->world;
    Vec4 position;
    ModelNode_GetPosition(node, &entity->transform, static_cast<const EntityBones*>(Model(entity)->boneSlots[world->frameIndex]),
                         &position);
    new NodeTextureEffect(world, EventAsset(event, 0x10), position);
    new ScreenBlurEffect(world, 0.3f, 0.425f, false);
}

// Places a bone by its entity's movingParts entry: the entry's frame, then the bone's own; vtable 0x82115DB0.
class PhysicsEntryHook final : public AnimBoneHook
{
public:
    void PlaceBone(const RenderGraph* graph, uint32_t bone, void* context, const Matrix44* parent,
             const Matrix44* local, Matrix44* out) const override; // 0x82348920
};
const PhysicsEntryHook kPhysicsEntryHook{}; // 0x82D9E5D8

// Puts a broken body's shape back as its asset has it.
void RestoreBreakable(GameWorld* world, void* body, const HavokAsset* asset)
{
    if (!HavokEntity_HasProperty(body, kPropertyBreakable))
        return;
    BreakOffPartsRegistry_RestoreBody(world->physics.breakOffParts, world->physics.breakOffUtil, world, body);
    void* const shape = const_cast<void*>(HavokEntity_Shape(body));
    if (HavokShape_Type(shape) == kMoppShape)
        HavokMoppShape_RestoreCode(shape, Caff_Pointer(asset->mainObject));
}

// Message 41: a decal facing the world's middle where the entity is.
void ShowHitLevelBoundary(Entity* entity)
{
    constexpr float kNearOrigin = 1e-4f;
    constexpr float kAlongX = 0.9f;
    constexpr float kSize = 20.0f;
    constexpr float kValue = 2.0f;
    if (!entity->world)
        return;
    QuadList* const list = Decals_GetHitLevelBoundaryBatch(entity->world);
    if (!list)
        return;
    const Vec4 position = entity->position;
    if (std::fabs(position.x) <= kNearOrigin && std::fabs(position.y) <= kNearOrigin &&
        std::fabs(position.z) <= kNearOrigin)
        return;
    const Vec4 normal = Vec3_Normalize(position);
    Vec4 direction;
    if (normal.x < kAlongX && normal.x > -kAlongX)
        direction = Vec4{0.0f, -normal.z, normal.y, 0.0f};
    else
        direction = Vec4{-normal.y, normal.x, 0.0f, 0.0f};
    direction = Vec3_Normalize(direction);
    DecalBatch_AddFacingQuad(entity->world, list, false, &normal, &direction, &position, kSize, kSize, kValue);
}

// Message 46.
void MoveToPosition(Entity* entity, const ActorMoveToMessage* message)
{
    constexpr uint32_t kPlaced = 4; // bodyFlags
    constexpr float kSettleTime = 0.5f;
    Entity_SetPositionAndAngles(entity, &message->position, message->angles);
    entity->velocity = message->velocity;
    entity->angularVelocity = kZero;
    entity->bodyFlags |= kPlaced;
    for (EntityNode* node = entity->node.firstChild; node; node = node->nextSibling)
    {
        Entity* const child = Entity_FromNode(node);
        Entity_UpdateTransform(child);
        child->bodyFlags |= kPlaced;
        child->wantedPosition = child->position;
    }
    entity->collisionInfo.sounds.silentTime = kSettleTime;
    entity->collisionInfo.effects.settleTime = kSettleTime;
    if (!entity->world || message->keepsCameraGroup)
        return;
    entity->areaBox = nullptr;
    if (message->cameraGroup)
    {
        entity->area =
            reinterpret_cast<EnclosedArea*>(Caff_Pointer(static_cast<uint32_t>(message->cameraGroup)));
        return;
    }
    entity->area = nullptr;
    EnclosedAreas_RemoveEntity(&entity->world->enclosedAreas, entity);
}

// Message 56.
void SceneInsert(Entity* entity, GameWorld* world)
{
    constexpr uint32_t kHiddenAtStart = 0x8000; // typeBits
    entity->world = world;
    avatar_CreateWorldPhysics(entity);
    if (entity->model && !SkipsPhysicsParts(entity))
    {
        avatar_CreateAttachmentBodies(entity, Model(entity), nullptr, 0);
        avatar_LinkMovingParts(&entity->movingPartList);
    }
    avatar_CreateRagdoll(entity);
    avatar_JoinNavigation(entity, world);
    if (!entity->node.parent)
        AppendChild(&world->entityRootNode, &entity->node);
    if (entity->model)
        avatar_Show(entity, world);
    if (const WorldEnvironment* const environment = world->environment)
        entity->environmentIndex = SortedBoxes_Add(environment->lightBoxes->boxes, entity->position, 2, 1, 0, 1.0f);
    if (!entity->keepsGridBox && avatar_UpdateGridBox(entity))
        ObjectGrid_UpdateEntry(&world->objectGrid, &entity->gridEntry);
    if (entity->attachment && entity->attachment->parent)
        Entity_JoinAttachmentParent(entity);
    Entity_RunCallouts(entity, kCalloutSceneInsert, nullptr);
    if (entity->typeBits & kHiddenAtStart)
    {
        const auto game = static_cast<uint32_t>(world->level->gameRef);
        if (!game || entity->gameRef == game)
        {
            avatar_Hide(entity, 1);
            entity->isHiddenAtStart = 1;
        }
    }
    avatar_JoinLevelScript(entity);
}

// Message 57.
void SceneInsertHavok(Entity* entity, const void* body)
{
    constexpr uint32_t kFewSlots = 0x200; // collisionFlags
    if (body != entity->rigidBody)
        return;
    const bool few = (entity->collisionFlags & kFewSlots) != 0;
    CollisionInfo_AttachToBody(&entity->collisionInfo, entity->rigidBody, entity->world, few ? 1 : 10, few ? 1 : 5,
                               few ? 1 : 3, static_cast<int32_t>(entity->collisionFlags & 4),
                               static_cast<int32_t>(entity->collisionFlags & 8));
    if (!entity->rigidBody)
        return;
    entity->centerOfMass = HavokRigidBody_CenterOfMassLocal(entity->rigidBody);
    entity->centerOfMass.w = 0.0f;
}

// Message 29.
void DeleteShapeReferences(Entity* entity, const WorldMessageRange* message)
{
    const auto* const begin = static_cast<const BrokenOffPart*>(message->begin);
    const auto* const end = static_cast<const BrokenOffPart*>(message->end);
    if (entity->collisionFlags & 1)
    {
        if (entity->collisionInfo.listener)
            CollisionInfoListener_ForgetBrokenOffParts(entity->collisionInfo.listener, entity->rigidBody, begin, end);
        for (const EntityBodyListener* it = InlineArray_Begin<EntityBodyListener>(entity->bodyListeners);
             it < InlineArray_End<EntityBodyListener>(entity->bodyListeners); ++it)
            CollisionInfoListener_ForgetBrokenOffParts(it->listener, it->body, begin, end);
    }
    for (const MovingPart* part = entity->movingParts; part < entity->movingPartsEnd; ++part)
    {
        if (part->worldState == 1 && part->collisionInfo.listener)
            CollisionInfoListener_ForgetBrokenOffParts(part->collisionInfo.listener, part->body, begin, end);
    }
}

// Message 131.
void RigidBodyRemoved(Entity* entity, void* body)
{
    if (entity->collisionFlags & 1)
    {
        CollisionInfo_RemoveContactsWith(&entity->collisionInfo, body, entity->rigidBody);
        for (const EntityBodyListener* it = InlineArray_Begin<EntityBodyListener>(entity->bodyListeners);
             it < InlineArray_End<EntityBodyListener>(entity->bodyListeners); ++it)
            CollisionInfoListener_RemoveRecordsForBody(it->listener, body);
    }
    for (MovingPart* part = entity->movingParts; part < entity->movingPartsEnd; ++part)
    {
        if (part->worldState == 1)
            CollisionInfo_RemoveContactsWith(&part->collisionInfo, body, part->body);
    }
}

// Message 120: the entity lets go of the one leaving, or of the world when that's itself.
void AvatarRemoved(Entity* entity, const void* removed)
{
    Entity_ForgetContactsWith(entity, static_cast<const Entity*>(removed));
    for (MovingPart* part = entity->movingParts; part < entity->movingPartsEnd; ++part)
    {
        if (part->worldState != 1)
            continue;
        CollisionInfo* const info = &part->collisionInfo;
        CollisionContact* end = InlineArray_End<CollisionContact>(info->contacts);
        for (CollisionContact* contact = InlineArray_Begin<CollisionContact>(info->contacts); contact < end; ++contact)
        {
            if (contact->otherEntity != removed)
                continue;
            const ptrdiff_t index = contact - InlineArray_Begin<CollisionContact>(info->contacts);
            InlineArray_RemoveUnordered(&info->records, info->records.data + index * info->records.elementSize);
            InlineArray_RemoveUnordered(&info->contacts, contact);
            --contact;
            --end;
        }
    }
    if (removed != entity)
        return;

    avatar_Hide(entity, 1);
    GameWorld* const world = entity->world;
    for (const AvatarAttachedFx* fx = InlineArray_Begin<AvatarAttachedFx>(entity->attachedEffects);
         fx < InlineArray_End<AvatarAttachedFx>(entity->attachedEffects); ++fx)
    {
        if (fx->emitterHandle == -1)
            continue;
        ParticleEmitter* const emitter = world->particles.tables[(fx->emitterHandle >> 8) & 0xFF]->entries[fx->emitterHandle & 0xFF];
        emitter->spawnInterval = -1.0f;
        emitter->flags |= kEmitterFlagEndWhenDone;
    }
    entity->attachedEffects.count = 0;
    entity->attachedEffects.end = entity->attachedEffects.data;
    ObjectGrid_RemoveEntry(&world->objectGrid, &entity->gridEntry, &entity->gridEntry.minCode, &entity->gridEntry.maxCode);
    for (EntitySound& sound : entity->soundSlots)
        AudioEmitter_Release(&sound.handle, true, 0);
    Audio_StopEntitySoundsInWorkspace(entity, world->audioWorkspace);
    if (entity->targetBox)
    {
        TargetBox_Destroy(&world->targets, entity->targetBox);
        entity->targetBox = nullptr;
    }
    Entity_RemoveFromPhysics(entity);
    if (entity->model && entity->world)
        ModelInstance_RemoveLights(Model(entity), entity->world);
    if (const WorldEnvironment* const environment = entity->world->environment)
    {
        if (entity->environmentIndex >= 0)
            SortedBoxes_Remove(environment->lightBoxes->boxes, entity->environmentIndex);
        entity->environmentIndex = -1;
    }
    if (entity->navigation)
    {
        Navigation_Free(entity->navigation);
        entity->navigation = nullptr;
    }
    Entity_LeaveParent(entity, 0);
    if (entity->avoidsRider)
    {
        WorldPhysics_RemovePhantom(&entity->world->physics, entity->riderPhantom, 1);
        hkReferencedObject_removeReference(entity->riderPhantom);
        entity->riderPhantom = nullptr;
        entity->avoidsRider = 0;
    }
    avatar_LeaveLevelScript(entity);
}

// Message 128.
void SceneEnd(Entity* entity)
{
    constexpr uint8_t kEnded = 4; // sceneState
    GameWorld* const world = entity->world;
    Entity_UnregisterStreamedTextures(entity, &world->textureGrid);
    if (!entity->removalLink.prev)
    {
        AppendWorldLink(&world->leavingObjects, &entity->removalLink);
        avatar_Hide(entity, 1);
        entity->queryMask = 0;
        entity->gridEntry.typeBits = 0;
    }
    if (entity->targetBox)
    {
        TargetBox_Destroy(&world->targets, entity->targetBox);
        entity->targetBox = nullptr;
    }
    entity->sceneState = kEnded;
}

// Message 140: the model and what's attached to it take the world's light again.
void LightingUpdated(Entity* entity)
{
    constexpr uint32_t kLit = 0x40; // drawFlags
    entity->drawFlags &= ~kLit;
    ModelInstance* const model = Model(entity);
    if (!model)
        return;
    model->renderGraph->flags &= ~kGraphAmbientSet;
    for (int32_t i = 0; i < model->attachmentCount; ++i)
        model->attachments[i].instance->renderGraph->flags &= ~kGraphAmbientSet;
}
} // namespace

// 0x82348920
void PhysicsEntryHook::PlaceBone(const RenderGraph*, uint32_t, void* context, const Matrix44* parent,
                           const Matrix44* local, Matrix44* out) const
{
    const auto* const entry = static_cast<const MovingPart*>(context);
    *out = Matrix44_Multiply(Matrix44_Multiply(entry->boneFrame, *local), *parent);
}

// 0x8229B7C0
ParticleSpawnParams* avatar_FillAttachedSpawnParams(Entity* entity, const ParticleSpawnAttach* attach,
                                                          int32_t scaled, int32_t angles)
{
    static ParticleSpawnParams params; // g_attachedFxSpawnParams
    params.attach = attach;
    Vector3_Store(params.position, entity->position);
    params.flags = kSpawnPosition | kSpawnAttach;
    if (angles)
    {
        Entity_GetWorldAngles(entity, params.angles);
        params.flags |= kSpawnAngles;
    }
    params.flags |= kSpawnScale;
    params.scale = scaled ? entity->modelScale * entity->scaleX : entity->scaleX;
    return &params;
}

// 0x822623A8. The event types by animEvent number; the others do nothing here.
void avatar_RunAnimationEvent(Entity* entity, const StateAnimationEventMessage* message)
{
    const AnimMixEvent* const event = message->event;
    const bool starts = message->phase == kAnimEventStart;
    switch (event->type)
    {
    case 0x04: // bits of the model's switches, cleared for as long as it runs
        if (ModelInstance* const model = Model(entity))
        {
            const size_t offset = static_cast<size_t>(EventValue<int16_t>(event, 0x10)) * sizeof(uint32_t);
            const uint32_t bits = EventValue<uint32_t>(event, 0x14);
            uint32_t word;
            std::memcpy(&word, model->sphereMasks + offset, sizeof(word));
            word = starts ? word & ~bits : word | bits;
            std::memcpy(model->sphereMasks + offset, &word, sizeof(word));
        }
        break;
    case 0x0C:
    case 0x22:
        if (starts && scene_control::Random() <= EventValue<float>(event, 0x24))
        {
            g_particleSpawnAttach.mode = kAttachKinds;
            g_particleSpawnAttach.entity = entity;
            g_particleSpawnAttach.attachPoint.kinds = EventValue<uint32_t>(event, 0x14);
            SpawnAttachedParticles(entity, event);
        }
        break;
    case 0x11:
        if (starts && scene_control::Random() <= EventValue<float>(event, 0x24))
        {
            g_particleSpawnAttach.mode = kAttachNode;
            g_particleSpawnAttach.entity = entity;
            g_particleSpawnAttach.attachPoint.id = EventValue<uint16_t>(event, 0x14);
            SpawnAttachedParticles(entity, event);
        }
        break;
    case 0x23:
        if (starts && entity->animSlots && !entity->animSlots->slots[0]->eventAnimation &&
            scene_control::Random() <= EventValue<float>(event, 0x24))
        {
            g_particleSpawnAttach.mode = kAttachBone;
            g_particleSpawnAttach.entity = entity;
            g_particleSpawnAttach.attachPoint.bone = EventValue<int32_t>(event, 0x14);
            SpawnAttachedParticles(entity, event);
        }
        break;
    case 0x15:
    {
        const float scale = EventScale(entity, event, 0x28);
        CameraEffect* const shake = CameraEffects_Add(static_cast<uint8_t>(EventValue<uint32_t>(event, 0x10)));
        shake->offset = EventValue<float>(event, 0x14) * scale;
        shake->decay = EventValue<float>(event, 0x18);
        if (EventValue<int32_t>(event, 0x1C))
        {
            shake->hasPosition = 1;
            shake->position = entity->position;
            shake->nearDistance = EventValue<float>(event, 0x20) * scale;
            shake->farDistance = EventValue<float>(event, 0x24) * scale;
        }
        break;
    }
    case 0x2A:
        if (AudioEmitter_IsPlaying(SlotSound(entity, 1)))
            break;
        [[fallthrough]];
    case 0x1A:
    case 0x1C:
    case 0x1E:
    case 0x1F:
        if (scene_control::Random() <= EventValue<float>(event, 0x18))
            PlayEventCue(entity, event, 0x10, 0x14);
        break;
    case 0x1B:
        if (!AudioEmitter_IsPlaying(SlotSound(entity, EventValue<int32_t>(event, 0x10))))
            PlayEventCue(entity, event, 0x10, 0x14);
        break;
    case 0x1D:
        if (AudioEmitter_IsPlaying(SlotSound(entity, EventValue<int32_t>(event, 0x10))))
            AudioEmitter_Release(SlotSound(entity, EventValue<int32_t>(event, 0x10)), true, 0);
        break;
    case 0x20:
        ParticleManager_SpawnFromAsset(&entity->world->particles, EventAsset(event, 0x10), nullptr);
        break;
    case 0x21:
        if (starts)
            entity->motionBlurTime = 0.0f;
        if (message->phase == kAnimEventRun)
        {
            const bool swap = EventValue<int32_t>(event, 0x14) != 0;
            const uint8_t index = EventValue<uint8_t>(event, 0x18);
            uint8_t old = 0;
            if (swap)
            {
                old = Entity_GetModelValue(entity, index);
                Entity_SetModelValue(entity, index, EventValue<uint8_t>(event, 0x19), false);
            }
            Entity_SpawnMotionBlur(entity, EventValue<float>(event, 0x10), &entity->motionBlurTime);
            if (swap)
                Entity_SetModelValue(entity, index, old, false);
        }
        break;
    case 0x25:
        if (starts)
            PlayRumble(entity, event);
        break;
    case 0x2B:
        if (*EventAsset(event, 0x14))
        {
            Audio_PlayCueHash(EventAsset(event, 0x14), entity->world->audioWorkspace, 1.0f);
            LevelScript_RecordCue(nullptr, EventAsset(event, 0x14), nullptr, nullptr, entity->world->audioWorkspace, false,
                                 nullptr, 1.0f);
        }
        break;
    case 0x2C:
        Entity_SetModelValue(entity, static_cast<uint8_t>(EventValue<uint32_t>(event, 0x10)),
                             static_cast<uint8_t>(EventValue<uint32_t>(event, 0x14)), false);
        break;
    case 0x2E:
    {
        ParticleSpawnParams params{};
        const bool turned = EventValue<int32_t>(event, 0x50) != 0;
        if (turned)
        {
            params.flags = kSpawnAngles;
            Entity_GetWorldAngles(entity, params.angles);
        }
        Entity_RunCallouts(entity, AvatarCallout_FindId(EventText(event, 0x10)), turned ? &params : nullptr);
        break;
    }
    case 0x2F:
        if (starts && entity->world && entity->model &&
            scene_control::Random() <= EventValue<float>(event, 0x54) && entity->world->effectManager)
        {
            const float strength = EventValue<float>(event, 0x50);
            SetNamedEffects(entity, EventText(event, 0x10), &strength);
        }
        break;
    case 0x30:
        if (starts && entity->world && entity->model && entity->world->effectManager)
            SetNamedEffects(entity, EventText(event, 0x10), nullptr);
        break;
    case 0x31:
        if (starts)
            ShowNodeTexture(entity, event);
        break;
    default:
        break;
    }
}

// 0x822A9590
void avatar_CreateRagdoll(Entity* entity)
{
    constexpr uint32_t kNoRoot = 0xFFFF;
    if (!entity->ragdollId)
        return;
    entity->ragdollHolder = Ragdoll_LoadFromAsset(Model(entity), &entity->ragdollId);
    const uint8_t flags[2] = {static_cast<uint8_t>(entity->hasFreeRagdollRoot == 0), 1};
    EntityRagdoll* const bodies = Ragdoll_CreateBodies(entity, entity->ragdollHolder, flags);
    entity->ragdoll = bodies;
    void* const physics = entity->world->physics.havokWorld;
    for (int32_t i = static_cast<int32_t>(bodies->ragdoll->entryCount) - 1; i >= 0; --i)
        hkpWorld_AddEntity(physics, bodies->bodies[i].rigidBody, 1);
    hkpPoweredChainMapper_AddConstraintsToWorld(physics, bodies->poweredChain);
    EntityAnimSlots* const slots = entity->animSlots;
    Entity_CreateRagdollNode(entity, slots, slots->rootIndex == kNoRoot ? nullptr : slots->nodes[slots->rootIndex]);
}

// 0x822B9E30
bool avatar_UpdateGridBox(Entity* entity)
{
    Vec4 low;
    Vec4 high;
    avatar_GetWorldAabb(entity, &low, &high);
    const auto still = [](const Vec4& a, const Vec4& b) {
        return std::fabs(a.x - b.x) <= kStillUnits && std::fabs(a.y - b.y) <= kStillUnits &&
               std::fabs(a.z - b.z) <= kStillUnits;
    };
    if (still(low, entity->worldBoxMin) && still(high, entity->worldBoxMax))
        return false;
    entity->worldBoxMin = low;
    entity->worldBoxMax = high;
    entity->gridEntry.min = low;
    entity->gridEntry.max = high;
    return true;
}

// 0x82349870
void avatar_LinkMovingParts(InlineArray* entries)
{
    MovingPart* const end = InlineArray_End<MovingPart>(*entries);
    for (MovingPart* entry = InlineArray_Begin<MovingPart>(*entries); entry < end; ++entry)
    {
        if (entry->body)
            hkpWorldObject_AddProperty(entry->body, kPropertyPhysicsEntry, reinterpret_cast<uintptr_t>(entry));
        if (entry->hasBone)
            continue;
        ModelInstanceAttachment* const attachment = entry->attachment;
        if (!attachment->animPlayer)
        {
            attachment->animPlayer = AnimPlayer_Create(attachment->instance);
            attachment->animSlots = EntityAnimSlots_Create(attachment->animPlayer, 1);
            AnimPlayer_PlayBorrowed(attachment->animPlayer, attachment->animSlots, 0.0f, kPlayerQueueFlags);
        }
        AnimPlayer_HookBone(attachment->animPlayer, static_cast<uint16_t>(entry->bone), &kPhysicsEntryHook, entry);
    }
}

// 0x822ADB18
void avatar_RestoreBrokenBodies(Entity* entity)
{
    if (entity->rigidBody)
        RestoreBreakable(entity->world, entity->rigidBody, entity->havokAsset);
    for (const EntityBodyPart* part = entity->bodyParts; part < entity->bodyPartsEnd; ++part)
    {
        if (part->body)
            RestoreBreakable(entity->world, part->body, static_cast<const HavokAsset*>(part->asset));
    }
}

// 0x825170A0. While recording, a keyframe of its handle; in a replay, its body is held still.
void avatar_JoinLevelScript(Entity* entity)
{
    LevelScript* const script = Level_CurrentScript();
    if (!script)
        return;
    if (script->isRecording && !script->isReplay)
    {
        if (ScriptHandle* const entry = ScriptHandles_Find(&script->handles, entity, 0))
            ScriptHandleKind_RecordKeyframe(entry->kindId, script, entry, 0);
    }
    if (script->isReplay)
    {
        script->restoresBodies = 1;
        ++entity->keyframedCount;
    }
}

// 0x82516F98
void avatar_LeaveLevelScript(Entity* entity)
{
    constexpr uint32_t kPoolStaying = 4;
    LevelScript* const script = Level_CurrentScript();
    if (!script)
        return;
    if (script->keepsHandles && !script->isReplay)
    {
        const ScriptHandle* const entry = ScriptHandles_Find(&script->handles, entity, 0);
        if (!entry || entry->pool != kPoolStaying)
            Replay_UnregisterAvatar(script, entity);
    }
    if (!script->isReplay)
        return;
    ReplayObjects_RemoveForAvatar(script, entity);
    if (script->followedEntity == entity)
        script->followedEntity = nullptr;
    if (script->ride == entity)
    {
        script->ride = nullptr;
        script->isRiding = 0;
    }
    for (LevelScriptScoreRow& row : script->scoreRows)
    {
        if (row.entity == entity)
            row.entity = nullptr;
    }
}

// 0x82301250
QuadList* Decals_GetHitLevelBoundaryBatch(GameWorld* world)
{
    constexpr int32_t kKind = 1;
    constexpr uint32_t kSlots = 1;
    if (!world->quadLists)
        world->quadLists = WorldQuadLists_Create();
    else
    {
        for (QuadList* list = world->quadLists->quadLists; list; list = list->next)
        {
            if (list->kind == kKind)
                return list;
        }
    }
    AssetId vertexShader;
    AssetId pixelShader;
    NamedAssets_Find("fxDecalHitLevelBoundaryVertexShader", &vertexShader);
    NamedAssets_Find("fxDecalHitLevelBoundaryPixelShader", &pixelShader);
    return DecalBatch_CreateAppend(&world->quadLists->quadLists, kKind, kSlots, &vertexShader, &pixelShader, nullptr, nullptr,
                                   nullptr);
}

// 0x822ADEE0. Clones each of the asset's systems, unless the asset has a chunk 5 to make them from.
void avatar_ClonePhysicsSystems(Entity* entity)
{
    constexpr uint32_t kChunkRagdoll = 5;
    HavokAsset* const asset = entity->havokAsset;
    if (!asset || (!asset->physicsData && !asset->physicsSystem))
        return;
    const auto* const chunks = reinterpret_cast<const HavokAssetChunk*>(Caff_Pointer(asset->chunkTable));
    for (uint32_t i = 0; i < asset->chunkCount; ++i)
    {
        if (chunks[i].type != kChunkRagdoll)
            continue;
        if (chunks[i].data)
            return;
        break;
    }
    if (asset->physicsData)
    {
        int32_t count = 0;
        HavokReferencedObject** const systems = HavokPhysicsData_Systems(Caff_Pointer(asset->physicsData), &count);
        for (int32_t i = 0; i < count; ++i)
        {
            auto** const slot = static_cast<HavokReferencedObject**>(InlineArray_Push(&entity->physicsSystemList));
            HavokReferencedObject* const system = PhysicsSystem_Clone(systems[i]);
            Entity_AddPhysicsSystem(entity, entity->rigidBody, asset, Model(entity), system, entity->transform, nullptr, 0,
                                     0, 0);
            *slot = system;
        }
    }
    if (asset->physicsSystem)
    {
        auto** const slot = static_cast<HavokReferencedObject**>(InlineArray_Push(&entity->physicsSystemList));
        HavokReferencedObject* const system =
            PhysicsSystem_Clone(reinterpret_cast<HavokReferencedObject*>(Caff_Pointer(asset->physicsSystem)));
        const auto* const chunk = static_cast<const HavokPhysicsChunk*>(HavokAsset_FindPhysicsChunk(asset));
        Entity_AddPhysicsSystem(entity, entity->rigidBody, asset, Model(entity), system, entity->transform, nullptr,
                                 chunk->partKeys, chunk->indices, chunk->indexCount);
        *slot = system;
    }
}

// 0x8229ED40. Its physics as it joins a world: its bodies, the probe of one that has it, its systems.
void avatar_CreateWorldPhysics(Entity* entity)
{
    avatar_CreateRigidBody(entity);
    if (void* const body = entity->rigidBody)
    {
        if (entity->makesProbe)
            Entity_MakeProbe(entity, body, entity->sinks != 0, entity->probeDragLevel);
        Entity_StartProbe(entity, body);
    }
    if (entity->model && !SkipsPhysicsParts(entity))
        avatar_ClonePhysicsSystems(entity);
}

// 0x8229C1C8. The script's handles are told before and after.
void Entity_JoinAttachmentParent(Entity* entity)
{
    EntityAttachment* const link = entity->attachment;
    if (!link)
        return;
    Entity* const parent = link->parent;
    LevelScript_RecordTransform(entity, true);
    LevelScript_RecordTransform(parent, true);
    link->attachMode = link->parentedAttachMode;
    Entity_MoveUnderParent(entity, link->parent);
    LevelScript_RecordTransform(entity, false);
    LevelScript_RecordTransform(link->parent, true);
    link->parent = nullptr;
}

// 0x8229C530
void Entity_MoveUnderParent(Entity* entity, Entity* parent)
{
    EntityNode* const children = entity->node.firstChild;
    entity->node.firstChild = nullptr;
    TreeNode_RemovePromoteChildren(&entity->node);
    AppendChild(&parent->node, &entity->node);
    if (children)
        AppendChild(&entity->node, children);
    entity->hasTransform = 0;
    entity->translation = kZero;
    entity->wantedPosition = kZero;
    Entity_UpdateTransform(entity);
    entity->hasTransform = 0;
    entity->rotation = kIdentityRotation;
    entity->wantedRotation = kIdentityRotation;
    Entity_UpdateTransform(entity);
    Entity_UpdateTransform(entity);
}

// 0x8229C788. One attached by a bone or point only has its transform built again.
void Entity_DetachFromParentNode(Entity* entity, Entity* parent)
{
    const int32_t mode = Entity_GetParentKind(entity);
    if (mode == 1)
        Entity_UpdateTransform(entity);
    if (mode != 2)
        return;
    EntityNode* const children = entity->node.firstChild;
    entity->node.firstChild = nullptr;
    TreeNode_RemovePromoteChildren(&entity->node);
    EntityNode* last = &parent->node;
    while (last->nextSibling)
        last = last->nextSibling;
    last->nextSibling = &entity->node;
    entity->node.parent = last->parent;
    if (children)
        AppendChild(&entity->node, children);
}

// 0x8229C690
void Entity_PlaceWithScale(Entity* entity, const Vec4* position, const float* angles, float scale)
{
    Entity_SetAngles(entity, angles, 0);
    entity->translation =
        Entity_GetParentKind(entity) ? TransformPoint(*position, entity->attachment->inverseParentFrame) : *position;
    entity->hasTransform = 0;
    entity->wantedPosition = entity->translation;
    Entity_UpdateTransform(entity);
    Entity_SetScale(entity, scale, 0);
    Entity_UpdateTransform(entity);
}

// 0x8229C0B8
void Entity_LeaveParent(Entity* entity, int32_t stop)
{
    Entity* const parent = Entity_GetParent(entity);
    if (!parent)
        return;
    const Matrix44& frame = entity->attachment->parentFrame;
    const float length = std::sqrt(frame.r[0].x * frame.r[0].x + frame.r[1].x * frame.r[1].x +
                                   frame.r[2].x * frame.r[2].x);
    const Vec4 position = entity->position;
    Entity_DetachFromParentNode(entity, parent);
    Mem_Free(entity->attachment);
    entity->attachment = nullptr;
    float angles[3];
    Entity_GetWorldAngles(parent, angles);
    Entity_PlaceWithScale(entity, &position, angles, length / parent->modelScale * entity->scaleZ);
    if (stop)
        entity->velocity = kZero;
}

// 0x8229DB88
ParticleEmitter* avatar_FindAttachedFx(Entity* entity, int32_t id)
{
    for (const AvatarAttachedFx* fx = InlineArray_Begin<AvatarAttachedFx>(entity->attachedEffects);
         fx < InlineArray_End<AvatarAttachedFx>(entity->attachedEffects); ++fx)
    {
        if (fx->id != id)
            continue;
        if (fx->needsSpawn)
            return nullptr;
        return entity->world->particles.tables[(fx->emitterHandle >> 8) & 0xFF]->entries[fx->emitterHandle & 0xFF];
    }
    return nullptr;
}

// 0x8220B938
void avatar_HandleMessage(Object* object, void* data)
{
    constexpr uint32_t kHidesInCutscenes = 0x800000; // of typeBits
    constexpr uint32_t kCountsStarts = 0x20000;      // likewise
    constexpr uint32_t kHiddenAtStart = 0x8000;      // likewise
    constexpr uint16_t kEventHeldSound = 0x1B;
    constexpr int32_t kReplayKindAvatar = 3;
    constexpr uint8_t kBegun = 3; // sceneState
    constexpr float kGlowScale = 4.0f;

    auto* const entity = reinterpret_cast<Entity*>(object);
    switch (static_cast<const WorldMessage*>(data)->type)
    {
    case kObjMsgGeneralGetScene:
        static_cast<WorldMessageWorld*>(data)->world = entity->world;
        break;
    case kObjMsgAvatarAnimationEvent:
        avatar_RunAnimationEvent(entity, static_cast<const StateAnimationEventMessage*>(data));
        break;
    case kObjMsgAvatarAnimationEventKillAnim:
    {
        const AnimMixEvent* const event = static_cast<const StateAnimationEventMessage*>(data)->event;
        if (event->type != kEventHeldSound)
            break;
        AudioEmitterHandle* const sound = SlotSound(entity, EventValue<int32_t>(event, 0x10));
        if (AudioEmitter_IsPlaying(sound))
            AudioEmitter_Release(sound, true, 0);
        break;
    }
    case kMsgAvatarSetAnim:
    {
        const auto* const message = static_cast<const WorldMessageSetAnim*>(data);
        EntityAnimSlots* const slots = Entity_GetOrCreateAnimSlots(entity, message->slot + 1);
        AnimRef ref;
        AnimRef_Init(&ref, &message->animation);
        EntityAnimSlots_PlayAnimation(slots, message->slot, Animation_Create(&ref, 0.0f, 1.0f, 0), &message->mixParams);
        break;
    }
    case kMsgAvatarSetPos:
    {
        const Vec4 position = static_cast<const WorldMessageSetPos*>(data)->position;
        entity->translation =
            Entity_GetParentKind(entity) ? TransformPoint(position, entity->attachment->inverseParentFrame) : position;
        entity->hasTransform = 0;
        entity->wantedPosition = entity->translation;
        Entity_UpdateTransform(entity);
        break;
    }
    case kMsgAvatarSetRot:
        Entity_SetAngles(entity, static_cast<const WorldMessageSetRot*>(data)->angles, 0);
        break;
    case kObjMsgAvatarEscapedBackground:
        if (!g_isOnline || !entity->netObject)
            Entity_RemoveWithChildren(entity, 0);
        break;
    case kObjMsgAvatarFlip:
    {
        auto* const flip = static_cast<WorldMessageFlip*>(data);
        if (avatar_StartFlip(entity, flip->body, flip->flipsUpright, &flip->flipperPosition, &flip->rotation, flip->isForced,
                                 flip->ignoresUpVector))
            ++flip->wasFlipped;
        break;
    }
    case kObjMsgAvatarDeleteShapeReferences:
        DeleteShapeReferences(entity, static_cast<const WorldMessageRange*>(data));
        break;
    case kMsgAvatarHitLevelBoundary:
        ShowHitLevelBoundary(entity);
        break;
    case kObjMsgAvatarGetDrawIndicator:
    {
        constexpr uint32_t kNoIndicator = 2; // stateFlags
        auto* const indicator = static_cast<BlockMessageDrawIndicator*>(data);
        indicator->position = indicator->usesMiddle ? MiddlePoint(entity) : entity->position;
        indicator->drawsArrow = !(entity->stateFlags & kNoIndicator);
        break;
    }
    case kObjMsgAvatarInEnclosedAccessPoint:
    {
        const auto* const point = static_cast<const MessageEnclosedPoint*>(data);
        entity->areaBox = point->accessPoint;
        entity->area = point->enclosedArea;
        break;
    }
    case kObjMsgAvatarLeftEnclosedArea:
        entity->area = nullptr;
        entity->areaBox = nullptr;
        break;
    case kObjMsgAvatarMoveToPosition:
        MoveToPosition(entity, static_cast<const ActorMoveToMessage*>(data));
        break;
    case kMsgAvatarPhysicalListRemove:
        Entity_RemoveFromPhysicalList(entity, true);
        break;
    case kMsgAvatarPhysicalListReturn:
        Entity_ReturnToPhysicalList(entity, static_cast<const MessageWord*>(data)->value);
        break;
    case kMsgAvatarPhysicalListReturnDefault:
        Entity_ReturnToPhysicalList(entity, entity->savedQueryMask);
        break;
    case kMsgAvatarRequestCameraCylinder:
    {
        auto* const cylinder = static_cast<MessageCameraCylinder*>(data);
        Entity_GetTargetShape(entity, cylinder->cylinder);
        cylinder->handled = 1;
        break;
    }
    case kObjMsgAvatarSceneInsert:
        SceneInsert(entity, static_cast<const WorldMessageWorld*>(data)->world);
        break;
    case kObjMsgAvatarSceneInsertHavok:
        SceneInsertHavok(entity, static_cast<const WorldMessageBody*>(data)->body);
        break;
    case kMsgAvatarSetEnclosedArea:
    {
        const int32_t id = static_cast<const MessageWord*>(data)->value;
        entity->area = nullptr;
        if (id)
        {
            const InlineArray& groups = entity->world->enclosedAreas;
            auto* const end = InlineArray_End<EnclosedArea>(groups);
            auto* const group = std::find_if(InlineArray_Begin<EnclosedArea>(groups), end,
                                             [id](const EnclosedArea& it) { return it.areaId == id; });
            if (group != end)
                entity->area = group;
        }
        entity->areaBox = nullptr;
        break;
    }
    case kObjMsgAvatarSetGlow:
    {
        const auto* const glow = static_cast<const MessageGlow*>(data);
        Entity_SetTintAndGlow(entity, glow->isOn, glow->colour, glow->strength, glow->seconds, kGlowScale, glow->once,
                             glow->pulses);
        break;
    }
    case kMsgAvatarVisibleListRemove:
        Entity_RemoveFromVisibleList(entity);
        break;
    case kMsgAvatarVisibleListReturn:
        Entity_ReturnToVisibleList(entity);
        break;
    case kVehicleMsgSceneReplayCreateFunctional:
        static_cast<MessageWord*>(data)->value = kReplayKindAvatar;
        break;
    case kObjMsgAvatarResetBreakable:
        avatar_RestoreBrokenBodies(entity);
        break;
    case kObjMsgSceneAvatarRemoved:
        AvatarRemoved(entity, static_cast<const WorldMessageAvatarInserted*>(data)->object);
        break;
    case kObjMsgSceneBegin:
        entity->sceneState = kBegun;
        Entity_RegisterStreamedTextures(entity);
        break;
    case kObjMsgSceneCutsceneAlloc:
        if (entity->typeBits & kHidesInCutscenes)
        {
            const auto game = static_cast<uint32_t>(entity->world->level->gameRef);
            if (!game || !entity->gameRef || (game & entity->gameRef))
            {
                avatar_Hide(entity, 1);
                entity->isHiddenByCutscene = 1;
            }
        }
        break;
    case kObjMsgSceneCutsceneFree:
        if ((entity->typeBits & kHidesInCutscenes) && entity->isHiddenByCutscene)
        {
            avatar_Show(entity, entity->world);
            entity->isHiddenByCutscene = 0;
        }
        break;
    case kObjMsgSceneEnd:
        SceneEnd(entity);
        break;
    case kMsgSceneMoveToPositionHavok:
        if (static_cast<const MessageEntity*>(data)->entity == entity)
            avatar_RejectTouchingBodies(entity);
        break;
    case kObjMsgScenePrepare:
        if (entity->animPlayer)
            AnimPlayer_Step(entity->animPlayer, 0.0f);
        Entity_PoseModel(entity, entity->world);
        break;
    case kObjMsgSceneRigidBodyRemoved:
        RigidBodyRemoved(entity, static_cast<const WorldMessageRigidBody*>(data)->body);
        break;
    case kObjMsgSceneStackDemotion:
        CollisionSounds_Reset(&entity->collisionInfo.sounds);
        CollisionEffects_RemoveAll(&entity->collisionInfo.effects, entity->world);
        break;
    case kObjMsgSceneLightingUpdated:
        LightingUpdated(entity);
        break;
    case kObjMsgObjectGetPosition:
    {
        auto* const position = static_cast<WorldMessagePosition*>(data);
        position->position = position->wantsMiddle ? MiddlePoint(entity) : entity->position;
        break;
    }
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(data)->state = 1;
        break;
    case kObjMsgObjectGetPenaltyState:
        static_cast<WorldMessagePenaltyState*>(data)->hasNoneYet = 1;
        break;
    case kObjMsgObjectGetHealth:
        static_cast<WorldMessageHealth*>(data)->health = 1.0f;
        break;
    case kMsgObjectGetScale:
        static_cast<MessageFloat*>(data)->scale = entity->scaleZ;
        break;
    case kObjMsgObjectGetVelocity:
        static_cast<MessageVelocity*>(data)->velocity = entity->velocity;
        break;
    case kObjMsgObjectGetScoreContribution:
        static_cast<WorldMessageScoreContribution*>(data)->points = static_cast<int32_t>(entity->scoreContribution);
        break;
    case kObjMsgObjectGetSkittleState:
        static_cast<WorldMessageSkittleState*>(data)->state = 0;
        break;
    case kObjMsgObjectGetGameRef:
        static_cast<MessageWord*>(data)->value = static_cast<int32_t>(entity->gameRef);
        break;
    case kObjMsgObjectGetCreatorPlayerId:
    {
        auto* const creator = static_cast<WorldMessageControllerPlayer*>(data);
        creator->player = entity->onlineOwner;
        creator->wasAnswered = 1;
        break;
    }
    case kMsgObjectGetIndicatorOverrideData:
    {
        auto* const indicator = static_cast<MessageIndicatorOverride*>(data);
        indicator->canShow = 1;
        indicator->entity = entity;
        indicator->model = 0;
        indicator->arrowRange = -1.0f;
        break;
    }
    case kObjMsgObjectGetSuitableForNetObject:
    {
        auto* const suitable = static_cast<WorldMessageSuitableForNetObject*>(data);
        suitable->isSuitable = entity->removalLink.prev == nullptr;
        suitable->wasAnswered = 1;
        break;
    }
    case kMsgBanjoChallengeStart:
        if ((entity->typeBits & kCountsStarts) && --entity->fixedCount == 0)
        {
            entity->setsMotionType = 1;
            entity->newMotionType = entity->laterMotionType;
        }
        break;
    case kMsgBanjoChallengeFullyInitialised:
        if ((entity->typeBits & kHiddenAtStart) && entity->isHiddenAtStart)
        {
            avatar_Show(entity, entity->world);
            entity->isHiddenAtStart = 0;
        }
        break;
    case kObjMsgBanjoChallengeCollectedObject:
        if (static_cast<const WorldMessageCollectedObject*>(data)->vanishes)
            new EntityBreakUpEffect(entity->world, entity, 1, 0, nullptr, nullptr, nullptr, nullptr);
        break;
    case kObjMsgBanjoChallengeCanCheckObjectsDistance:
        static_cast<MessageWord*>(data)->value = 1;
        break;
    case kVehicleMsgCanBeBung:
    {
        auto* const bung = static_cast<VehicleMessageBung*>(data);
        float limit;
        std::memcpy(&limit, &bung->massLimit, sizeof(limit));
        bung->mass = entity->mass;
        bung->canBeBung = entity->mass >= limit;
        break;
    }
    default:
        break;
    }
}
