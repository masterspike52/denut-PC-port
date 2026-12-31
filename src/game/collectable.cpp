#include "game/collectable.h"

#include <cmath>
#include <cstring>

#include "core/array.h"
#include "core/block_pool.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "game/achievements.h"
#include "game/anim_player.h"
#include "game/asset_handlers.h"
#include "game/avatar_callouts.h"
#include "game/avatars_showdown_town_util.h"
#include "game/camera.h"
#include "game/challenges.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/fixed_pool.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/physics_audio.h"
#include "game/physics_sounds.h"
#include "game/profiles.h"
#include "game/r1_audio.h"
#include "game/replay_recorder.h"
#include "game/session.h"
#include "game/state_common.h"
#include "game/ui.h"
#include "game/vehicle_spawn.h"
#include "game/world_info.h"
#include "game/worlds.h"

namespace
{
constexpr int32_t kKindHidden = 2;   // drawn with flag 0x400000, and gone as soon as something knocks it
constexpr int32_t kKindPhysical = 3; // the entity's own body, with no items
constexpr int32_t kPartsPerEntity = 400;
constexpr int32_t kPartHandle = 3;
constexpr int32_t kPartPool = 15;
constexpr uint32_t kPropertyVehicle = 0x2009;
constexpr uint32_t kPropertyPlayerCharacter = 0x200C;
constexpr uint32_t kPropertyOtherCharacter = 0x200D;

EntityAvatarCollectableState& Fields(Entity* entity)
{
    return entity->collectable;
}

CollectableItem* Begin(Entity* entity)
{
    return InlineArray_Begin<CollectableItem>(Fields(entity).items);
}

CollectableItem* End(Entity* entity)
{
    return InlineArray_End<CollectableItem>(Fields(entity).items);
}

Vec4 Position(const CollectableItem* item)
{
    return Vec4{item->position[0], item->position[1], item->position[2], 0.0f};
}

// hkpMotion::MOTION_KEYFRAMED or MOTION_FIXED.
bool IsKeyframedOrFixed(const void* body)
{
    const uint8_t type = HavokEntity_MotionType(body);
    return type == 6 || type == 7;
}

void SetMotionType(void* body, int32_t type)
{
    hkpRigidBody_SetMotionType(static_cast<HavokRigidBody*>(body), type, 1, 0);
}

LevelScript* Recording(LevelScript* script)
{
    return script && script->isRecording && !script->isReplay ? script : nullptr;
}

// The script of the entity's world, or the current one, while it keeps handles.
LevelScript* RecordingScript(const Entity* entity)
{
    return Recording(entity->world ? &entity->world->level->script : Level_CurrentScript());
}

void* PartKey(const ScriptHandle* handle, int32_t index)
{
    return reinterpret_cast<void*>(static_cast<uintptr_t>(kPartsPerEntity * handle->id + index));
}

bool PlayerHasFlag(uint32_t flag)
{
    return (g_session.players[0]->flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
}

const HavokCdBody* Root(const HavokCdBody* body)
{
    while (const HavokCdBody* const parent = HavokCdBody_Parent(body))
        body = parent;
    return body;
}

// The hook at 0x82D9EB28, vtable 0x82000B14: turns the bone about its own y axis by the float at context.
class SpinHook final : public AnimBoneHook
{
public:
    // 0x82260740
    void PlaceBone(const RenderGraph*, uint32_t, void* context, const Matrix44* parent, const Matrix44* local,
             Matrix44* out) const override
    {
        Matrix44 turn;
        Matrix44_SetRotationY(&turn, *static_cast<const float*>(context));
        *out = Matrix44_Multiply(Matrix44_Multiply(turn, *local), *parent);
    }
};
const SpinHook kSpinHook{}; // 0x82D9EB28

// 0x823E8448. The angle comes in degrees from the list but is taken as radians.
void Collectable_AddItem(Entity* entity, uint32_t index, uint16_t id, float angle, bool lower,
                                          bool moved, const Vec4& position, const Vec4& offset)
{
    auto* const item = static_cast<CollectableItem*>(InlineArray_Push(&Fields(entity).items));
    const Vec4 at =
        lower ? Vec4{position.x - offset.x, position.y - offset.y, position.z - offset.z, 0.0f} : position;
    Vector3_Store(item->position, at);
    const float angles[3] = {0.0f, angle, 0.0f};
    item->rotation = Quat_Normalize(Quat_FromEuler(angles));
    item->body = nullptr;
    item->effect = nullptr;
    item->listener = nullptr;
    item->lastImpactTime = -1.0f;
    item->idAndFlags = (index << 22) | id;
    if (moved)
        item->idAndFlags |= kCollectableMoved;
}

// 0x823E89C0. Gives each item its body in the world, keyframed until touched when it has an element.
void Collectable_CreateItemBodies(Entity* entity, GameWorld* world)
{
    constexpr int32_t kLoadedShapes = 1;
    constexpr int32_t kLoadedPackfile = 4;
    constexpr uint32_t kPropertyCollectable = 0x200B;
    constexpr uint32_t kPropertyCounted = 0x2023;
    HavokAsset* const asset = entity->havokAsset;
    if (!asset)
        return;
    HavokMassProperties mass{};
    if (asset->loaderKind == kLoadedShapes)
        HavokShapesChunk_GetMassProperties(HavokAsset_FindShapesChunk(asset), &mass, entity->mass);
    else if (asset->loaderKind == kLoadedPackfile)
        HavokPackfileChunk_GetMassProperties(HavokAsset_FindPackfileChunk(asset), &mass, entity->mass);
    else
        return;
    const auto* const shape = reinterpret_cast<const HavokReferencedObject*>(Caff_Pointer(asset->mainObject));
    if (!shape)
        return;
    mass.centerOfMass.x += entity->centerOfMassOffset.x;
    mass.centerOfMass.y += entity->centerOfMassOffset.y;
    mass.centerOfMass.z += entity->centerOfMassOffset.z;
    mass.centerOfMass.w += entity->centerOfMassOffset.w;
    CollectableItem* const end = End(entity);
    for (CollectableItem* item = Begin(entity); item < end; ++item)
    {
        void* const body = RigidBody_CreateDynamic(shape, entity, 2, &mass, entity->friction, entity->restitution,
                                                   Position(item), item->rotation);
        item->body = body;
        item->listener = new CollectableListener;
        hkpEntity_AddCollisionListener(body, static_cast<HavokCollisionListener*>(item->listener));
        HavokEntity_CompactCollisionListeners(body);
        HavokRigidBody_SetDamping(body, HavokRigidBody_LinearDamping(body),
                                  HavokRigidBody_AngularDamping(body) * 50.0f);
        HavokEntity_SetQuality(body, 5);
        HavokEntity_SetFilterInfoWord(body, 2);
        hkpWorldObject_AddProperty(body, kPropertyCollectable, 1);
        hkpWorldObject_AddProperty(body, kPropertyCounted, 1);
        const bool placed = (item->idAndFlags & 0xFFFF) != 0;
        if (placed)
        {
            SetMotionType(body, 6);
            item->idAndFlags |= kCollectableKeyframed;
        }
        WorldPhysics_AddBody(&world->physics, body, placed);
    }
}

// 0x823E8CB0. Something knocked the item with the body loose.
void Collectable_KnockItemLoose(Entity* entity, void* body)
{
    CollectableItem* const end = End(entity);
    for (CollectableItem* item = Begin(entity); item < end; ++item)
    {
        if (item->body != body)
            continue;
        SetMotionType(body, 1);
        if (Fields(entity).kind != kKindHidden)
            item->idAndFlags = (item->idAndFlags & 0xFFFAFFFF) | kCollectableMoved;
        return;
    }
}

// 0x823E8D38. Takes the item, its body and its effect out of the world and off the recording.
void Collectable_RemoveItem(Entity* entity, InlineArray* items, CollectableItem* item, GameWorld* world)
{
    constexpr int32_t kEventPartHidden = 106;
    if (LevelScript* const script = RecordingScript(entity))
    {
        if (const ScriptHandle* const handle = ScriptHandles_Find(&script->handles, entity, 0))
        {
            void* const key = PartKey(handle, item->idAndFlags >> 22);
            if (ScriptHandle* const part = ScriptHandles_Find(&script->handles, key, kPartHandle))
            {
                const uint32_t id = part->id;
                script->recorder->RecordEvent(script, kEventPartHidden, &id);
                ScriptHandles_Remove(&script->handles, part);
            }
        }
    }
    void* const body = item->body;
    if (item->listener)
    {
        hkpEntity_RemoveCollisionListener(body, static_cast<HavokCollisionListener*>(item->listener));
        delete item->listener;
        item->listener = nullptr;
    }
    HavokEntity_CompactCollisionListeners(body);
    if (item->effect)
    {
        EffectManager_RemoveEffect(world->effectManager, item->effect);
        item->effect = nullptr;
    }
    item->body = nullptr;
    InlineArray_RemoveUnordered(items, item);
    WorldPhysics_RemoveBody(&world->physics, world, body, 1);
    hkReferencedObject_removeReference(body);
}

// 0x823E8EA8. What an item being taken gives: the notes to who's player, the objectives' message, the callout, the
// effect, and the dialog when it's the first.
void Collectable_OnItemTaken(Entity* entity, Entity* who, const Vec4* position, int32_t index)
{
    constexpr int32_t kCalloutCollected = 147;
    constexpr uint32_t kCountsAsCollected = 1;
    constexpr uint32_t kCountsAsDestroyed = 0x10;
    const EntityAvatarCollectableState& own = Fields(entity);
    GameWorld* const world = entity->world;
    if (who && who->player)
        Player_GiveCollectable(who->player, own.kind, index, world->levelNumber, own.noteCount);
    const bool inChallenge = (entity->gameRef & world->level->gameRef) != 0;
    if ((entity->typeBits & kCountsAsCollected) && inChallenge)
    {
        WorldMessageCollectedObject message{};
        WorldMessage_Init(&message, kObjMsgBanjoChallengeCollectedObject);
        message.object = reinterpret_cast<WorldEntityObject*>(entity);
        message.collector = who;
        message.vanishes = 0;
        message.wasCounted = 0;
        WorldMessages_Post(world, &message);
    }
    else if ((entity->typeBits & kCountsAsDestroyed) && inChallenge)
    {
        WorldMessageDestroyedObject message{};
        WorldMessage_Init(&message, kObjMsgBanjoChallengeDestroyedObject);
        message.position = *position;
        message.points = own.noteCount;
        WorldMessages_Post(world, &message);
    }
    ParticleSpawnParams params{};
    params.flags = 1;
    Vector3_Store(params.position, *position);
    Entity_RunCallouts(entity, kCalloutCollected, &params);
    if (own.collectedEffect)
        World_SpawnEffect(world, &own.collectedEffect, position, 1.0f, nullptr, nullptr, nullptr, nullptr);
    if (own.firstDialog && own.dialogFlag && !PlayerHasFlag(own.dialogFlag))
        Fields(entity).wantsDialog = 1;
}

// An item going in or out of the water splashes where it crossed the surface since the last step.
void UpdateInWater(Entity* entity, CollectableItem* item, const Vec4& position, LevelWater* water)
{
    float height = 0.0f; // the Xbox leaves it unset without water
    const bool inWater =
        water && LevelWater_GetHeight(water, &position.x, &height, nullptr, 0) && position.y <= height;
    if (((item->idAndFlags & kCollectableInWater) != 0) != inWater)
    {
        const Vec4 velocity = HavokRigidBody_LinearVelocity(item->body);
        const float dt = entity->frameTime;
        const Vec4 previous{position.x - velocity.x * dt, position.y - velocity.y * dt, position.z - velocity.z * dt,
                            position.w - velocity.w * dt};
        const float fall = position.y - previous.y;
        if (std::fabs(fall) > 0.01f)
        {
            const float ratio = (position.y - height) / fall;
            const float t = !(ratio >= 0.0f) ? 0.0f : ratio >= 1.0f ? 1.0f : ratio;
            PhysicsObject_PlayWaterSplashAudio(entity, 0.5f,
                                               Vec4{previous.x + (position.x - previous.x) * t,
                                                    previous.y + (position.y - previous.y) * t,
                                                    previous.z + (position.z - previous.z) * t,
                                                    previous.w + (position.w - previous.w) * t});
        }
    }
    if (inWater)
        item->idAndFlags |= kCollectableInWater;
    else
        item->idAndFlags &= ~kCollectableInWater;
}

// The impact sound of an item, twice a second at most.
void PlayImpact(Entity* entity, CollectableItem* item, GameWorld* world, const Vec4& position)
{
    const float impact = std::fabs(item->listener->contactSpeed);
    const float now = world->clock.time;
    if (impact <= 0.5f || now - item->lastImpactTime <= 0.5f)
        return;
    const int32_t index = PhysicsAudio_FindSoundAtPoint(entity, &entity->collisionInfo.sounds, nullptr, entity->position, entity->rotation,
                                             Vec4{0.0f, 0.0f, 0.0f, 0.0f});
    const auto* const sound = reinterpret_cast<const PhysicsSound*>(g_physicsSounds) + index;
    void* const handle = World_PlayCue(world, &sound->impactCue, &position, nullptr, 1.0f);
    AudioEmitter_SetSliderValue(handle, "impact_force", Math_Remap(impact, 0.5f, 20.0f, 0.0f, 1.0f));
    item->lastImpactTime = now;
}
} // namespace

void* CollectableListener::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

// 0x82384520
void CollectableListener::operator delete(void* p)
{
    Mem_Free(p);
}

void CollectableListener::Reset()
{
    contactSpeed = 0.0f;
    touchingBody = nullptr;
    isPlayerTouch = 0;
    wasTouched = 0;
    lastContactBody = nullptr;
}

// 0x82384568. A player's touch is dropped and reported at once, any other character's just dropped; another moving
// body frees the collectable's own.
void CollectableListener::contactPointAddedCallback(HavokContactPointAddedEvent* event)
{
    const HavokCdBody* own = event->bodyA;
    const HavokCdBody* touching = event->bodyB;
    if (event->callbackBody != HavokCollidable_Entity(Root(own)))
    {
        own = event->bodyB;
        touching = event->bodyA;
    }
    void* const other = HavokCollidable_Entity(Root(touching));
    if (other && !IsKeyframedOrFixed(other))
    {
        if (HavokEntity_HasProperty(other, kPropertyPlayerCharacter))
        {
            event->isRejected = 1;
            isPlayerTouch = 1;
            touchingBody = other;
            wasTouched = 1;
            contactSpeed = 0.0f;
            return;
        }
        if (HavokEntity_HasProperty(other, kPropertyOtherCharacter))
        {
            event->isRejected = 1;
            return;
        }
        if (!isDynamic)
        {
            SetMotionType(HavokCollidable_Entity(Root(own)), 1);
            isDynamic = 1;
        }
    }
    if (!event->type && !wasTouched)
        lastContactBody = other;
}

// 0x82384770
void CollectableListener::contactPointConfirmedCallback(void* event)
{
    const auto* const point = static_cast<const HavokContactPointConfirmedEvent*>(event);
    if (wasTouched || point->separatingSpeed >= -minContactSpeed)
        return;
    const HavokCdBody* touching = point->bodyA;
    if (point->callbackBody == HavokCollidable_Entity(touching))
        touching = point->bodyB;
    void* other = HavokCollidable_Entity(touching);
    if (!point->type)
    {
        other = lastContactBody;
        if (!other)
            return;
    }
    touchingBody = other;
    wasTouched = 1;
    contactSpeed = point->separatingSpeed;
}

// 0x823E7FC8
void Collectable_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(CollectableParams);
}

// 0x823E7FE0
const ObjectClass* Collectable_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = Collectable_GetSize;
        table.init = Collectable_Init;
        table.destroy = Collectable_Destroy;
        table.handleMessage = Collectable_HandleMessage;
        table.step = Collectable_Step;
        table.stepAfterPhysics = PhysicsObject_HandleImpact;
        table.addToDrawList = Collectable_AddToDrawList;
        return table;
    }();
    return &objectClass;
}

// 0x823E8080. A physical one the player already has isn't made; the check reads fields only filled in below, so it
// never holds.
int32_t Collectable_Init(Object* object, const ObjCreateParams* createParams)
{
    constexpr uint32_t kMaxLevels = 6;
    const auto* const params = static_cast<const CollectableParams*>(createParams);
    auto* const entity = reinterpret_cast<Entity*>(object);
    EntityAvatarCollectableState& own = Fields(entity);
    const auto* const list =
        params->places ? reinterpret_cast<const Array*>(Caff_Pointer(params->places)) : nullptr;
    uint32_t capacity = 0;
    if (list)
        capacity = 25;
    else if (params->kind != kKindPhysical)
        capacity = 1;
    if (capacity)
        own.usesItems = 1;
    InlineArray_Init(&own.items, sizeof(CollectableItem), capacity, 0);
    if (own.usesItems)
    {
        const float scale = entity->modelScale * entity->scaleZ;
        const Vec4 offset{entity->capsuleBase.x * scale, entity->capsuleBase.y * scale, entity->capsuleBase.z * scale,
                          entity->capsuleBase.w * scale};
        if (list)
        {
            const auto* const end = reinterpret_cast<const CollectablePlacement*>(list->end);
            for (auto* entry = reinterpret_cast<const CollectablePlacement*>(list->begin); entry < end;
                 ++entry)
                Collectable_AddItem(entity, entry->indexAndMoved >> 1, entry->elementId,
                                                     static_cast<float>(entry->angleAndLower >> 1), entry->angleAndLower & 1,
                                                     entry->indexAndMoved & 1,
                                                     Vec4{entry->position[0], entry->position[1], entry->position[2], 0.0f},
                                                     offset);
        }
        else
        {
            float angles[3];
            Entity_GetWorldAngles(entity, angles);
            Collectable_AddItem(entity, own.index, 0, angles[1], false, false, entity->position, offset);
        }
        auto* const model = reinterpret_cast<ModelInstance*>(entity->model);
        if (params->modelId)
        {
            own.levelCount = static_cast<int32_t>(RenderGraph_GetLodDistances(model->renderGraph->graph, own.levelDistances, kMaxLevels));
            if (own.levelCount > 0)
                --own.levelCount;
            for (int32_t i = 0; i < own.levelCount; ++i)
            {
                own.levelDistances[i] = own.levelDistances[i + 1] * own.levelDistances[i + 1];
                own.levelModels[i] = ModelInstance_Create(&params->modelId, 0, nullptr, nullptr);
            }
        }
        entity->bodyFlags = (entity->bodyFlags & ~8u) | 0x100;
        entity->drawFlags |= 0x40000;
        if (params->kind == kKindHidden)
            entity->drawFlags |= 0x400000;
        if (!entity->animPlayer)
            entity->animPlayer = AnimPlayer_Create(model);
        AnimPlayer_HookBone(entity->animPlayer, static_cast<uint16_t>(Entity_GetSkeletonBoneIndex(entity, 0)), &kSpinHook,
                             &own.spinAngle);
    }
    else
    {
        const auto* const world = reinterpret_cast<const GameWorld*>(Caff_Pointer(params->worldAddress));
        if (Player_HasCollectable(g_session.players[0], own.kind, own.index, world->levelNumber))
            return 0;
    }
    entity->collisionFlags = (entity->collisionFlags | 4) & ~1u;
    own.firstDialog = params->firstDialog;
    own.dialogFlag = showdown_town::GameFlagByName(params->dialogFlagName);
    own.nearEffect = params->nearEffect;
    own.collectedEffect = params->collectedEffect;
    own.kind = static_cast<uint8_t>(params->kind);
    own.index = static_cast<uint16_t>(params->index);
    own.noteCount = static_cast<uint16_t>(params->noteCount);
    return 1;
}

// 0x823E83B8
void Collectable_Destroy(Object* object)
{
    auto* const entity = reinterpret_cast<Entity*>(object);
    EntityAvatarCollectableState& own = Fields(entity);
    if (LevelScript* const script = Recording(Level_CurrentScript()))
        LevelScript_RemovePartHandles(script, entity);
    InlineArray_Free(&own.items);
    for (int32_t i = 0; i < own.levelCount; ++i)
    {
        if (!own.levelModels[i])
            continue;
        DelayedRelease_Schedule(own.levelModels[i]);
        own.levelModels[i] = nullptr;
    }
    own.levelCount = 0;
}

// 0x821D4488
void Collectable_HandleMessage(Object* object, void* message)
{
    constexpr int32_t kCalloutReset = 198;
    auto* const entity = reinterpret_cast<Entity*>(object);
    EntityAvatarCollectableState& own = Fields(entity);
    const auto knock = [entity](void* body) {
        if (IsKeyframedOrFixed(body))
            Collectable_KnockItemLoose(entity, body);
    };
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgAvatarCarryActionAdded:
        if (own.usesItems)
            knock(static_cast<const StateCarryMessage*>(message)->body);
        break;
    case kObjMsgAvatarContactAdded:
        knock(static_cast<const WorldMessageContactAdded*>(message)->body);
        break;
    case kMsgAvatarHitByActor:
        if (own.usesItems)
        {
            const Array* const hits = static_cast<const WorldMessageHitByActor*>(message)->hits;
            const auto* const end = reinterpret_cast<const CastHit*>(hits->end);
            for (auto* hit = reinterpret_cast<const CastHit*>(hits->begin); hit < end; ++hit)
            {
                if (hit->body)
                    knock(hit->body);
            }
        }
        break;
    case kObjMsgAvatarSceneInsert:
        avatar_HandleMessage(object, message);
        if (own.usesItems)
            Collectable_CreateItemBodies(entity, entity->world);
        return;
    case kObjMsgAvatarSerialise:
        if (own.usesItems)
        {
            WorldPendingTask* const task = static_cast<const WorldMessageSerialise*>(message)->task;
            const CollectableItem* const end = End(entity);
            for (const CollectableItem* item = Begin(entity); item < end; ++item)
            {
                const uint32_t id = item->idAndFlags & 0xFFFF;
                if (!id || !(item->idAndFlags & kCollectableMoved))
                    continue;
                const Vec4 position = Position(item);
                WorldPendingTask_AddPlacement(task, &position, &item->rotation, 0, 0, id, 0);
            }
        }
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const auto* const removed = static_cast<const WorldMessageAvatarInserted*>(message);
        if (removed->object != entity)
            break;
        while (End(entity) != Begin(entity))
            Collectable_RemoveItem(entity, &own.items, Begin(entity), removed->world);
        if (LevelScript* const script = Recording(Level_CurrentScript()))
            LevelScript_RemovePartHandles(script, entity);
        break;
    }
    case kObjMsgSceneBegin:
        if (!own.usesItems && entity->rigidBody && entity->elementId)
            hkpEntity_Deactivate(entity->rigidBody);
        break;
    case kObjMsgSceneRigidBodyRemoved:
        if (own.usesItems)
        {
            const void* const body = static_cast<const WorldMessageRigidBody*>(message)->body;
            const CollectableItem* const end = End(entity);
            for (const CollectableItem* item = Begin(entity); item < end; ++item)
            {
                if (!body || body == item->body || (item->listener && item->listener->Touched() == body))
                    item->listener->Reset();
            }
        }
        break;
    case kObjMsgBanjoCollectableReset:
        if (entity->rigidBody)
        {
            const auto* const reset = static_cast<const WorldMessageCollectableReset*>(message);
            hkpRigidBody_setPositionAndRotation(entity->rigidBody, &reset->position, &reset->rotation);
            HavokRigidBody_SetVelocities(entity->rigidBody, reset->linearVelocity, reset->angularVelocity);
        }
        Entity_RunCallouts(entity, kCalloutReset, nullptr);
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82254D68. Its step: spins the bone, hands the pose on to the levels of detail and plays the dialog it owes once
// nothing else is up.
void Collectable_Step(Entity* entity, GameWorld* world)
{
    constexpr float kSpinSpeed = 9.424778f;
    constexpr float kTwoPi = 6.2831855f;
    avatar_Step(entity, world);
    EntityAvatarCollectableState& own = Fields(entity);
    if (own.usesItems)
    {
        own.spinAngle = entity->frameTime * kSpinSpeed + own.spinAngle;
        if (own.spinAngle >= kTwoPi)
            own.spinAngle -= kTwoPi;
        const auto* const model = reinterpret_cast<const ModelInstance*>(entity->model);
        const auto* const from =
            entity->world && model ? static_cast<const EntityBones*>(model->boneSlots[entity->world->frameIndex]) : nullptr;
        for (int32_t i = 0; from && i < own.levelCount; ++i)
        {
            // The Xbox copies from or to null when a buffer's hasNoBones is set.
            auto* const to = static_cast<EntityBones*>(own.levelModels[i]->boneSlots[world->frameIndex]);
            if (!from->hasNoBones && !to->hasNoBones)
                std::memcpy(to->matrices, from->matrices, sizeof(Matrix44) * to->boneCount);
        }
    }
    if (!own.wantsDialog)
        return;
    auto* const queue = reinterpret_cast<RingQueueHolder*>(world->level->dialogQueue);
    if (RingQueue_Count(queue) || world->holds.holdCounts[1] || world->holds.releaseTimers[1] > 0.0f)
        return;
    if (!PlayerHasFlag(own.dialogFlag))
    {
        Profile* const player = g_session.players[0];
        Dialog_QueueAsset(queue, &own.firstDialog, nullptr, player, "", 1, nullptr, 0, nullptr, 0, 0, 0, 0);
        Player_SetFlag(player, 0, own.dialogFlag, true);
    }
    own.wantsDialog = 0;
}

// 0x8221E218. Adds each item to the draw list at its level of detail, and gives it its effect within 80 units.
WorldDrawEntry* Collectable_AddToDrawList(Entity* entity, void* const* localPlayers,
                                                                    WorldDrawList* list)
{
    constexpr float kEffectDistanceSq = 6400.0f;
    EntityAvatarCollectableState& own = Fields(entity);
    if (!own.usesItems)
        return entity->model ? Entity_AddToDrawList(entity, localPlayers, list) : nullptr;

    GameWorld* const world = entity->world;
    auto* const model = reinterpret_cast<ModelInstance*>(entity->model);
    const uint32_t flags = entity->drawFlags;
    const float radius = entity->modelScale * entity->sphereRadius * entity->scaleZ;
    const Vec4 tint = Entity_GetColour(entity);
    const Vec4 eye = g_currentCamera ? g_currentCamera->position : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    CollectableItem* const end = End(entity);
    for (CollectableItem* item = Begin(entity); item < end; ++item)
    {
        WorldDrawEntry* const entry = WorldDrawList_AddEntry(list);
        const Vec4 position = Position(item);
        Matrix44 matrix = Matrix44_RotationQuaternion(item->rotation);
        matrix.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
        *entry->frames = matrix;
        const float x = position.x - eye.x;
        const float y = position.y - eye.y;
        const float z = position.z - eye.z;
        const float distanceSq = x * x + y * y + z * z;
        ModelInstance* drawn = model;
        for (int32_t i = own.levelCount - 1; i >= 0; --i)
        {
            if (distanceSq > own.levelDistances[i])
            {
                drawn = own.levelModels[i];
                break;
            }
        }
        if (distanceSq >= kEffectDistanceSq)
        {
            if (item->effect)
            {
                EffectManager_RemoveEffect(world->effectManager, item->effect);
                item->effect = nullptr;
            }
        }
        else if (!item->effect && own.nearEffect)
            item->effect =
                World_SpawnEffect(world, &own.nearEffect, &position, -1.0f, nullptr, nullptr, nullptr, nullptr);
        entry->radius = radius;
        entry->model = drawn;
        entry->center = position;
        entry->color[0] = tint.x;
        entry->color[1] = tint.y;
        entry->color[2] = tint.z;
        entry->color[3] = tint.w;
        entry->flags[0] = flags;
        entry->flags[1] = flags;
        if (LevelScript* const script = RecordingScript(entity))
            LevelScript_UpdatePartHandle(script, entity, static_cast<int32_t>(item->idAndFlags >> 22), entry);
    }
    return nullptr;
}

// 0x8221EAA0. Its step after the physics: takes the items a player touched, sounds the impacts and splashes, and
// has the ones knocked loose stay where they end up.
void PhysicsObject_HandleImpact(Entity* entity, GameWorld* world)
{
    EntityAvatarCollectableState& own = Fields(entity);
    if (!own.usesItems)
    {
        avatar_StepAfterPhysics(entity, world);
        return;
    }
    // Taking an item puts the last one in its place, which is gone through next.
    const auto take = [entity, world, &own](CollectableItem* item) {
        Collectable_RemoveItem(entity, &own.items, item, world);
    };
    for (CollectableItem* item = Begin(entity); item < End(entity);)
    {
        const int32_t index = static_cast<int32_t>(item->idAndFlags >> 22);
        Vec4 position;
        HavokRigidBody_GetCurrentPositionAndRotation(item->body, &position, &item->rotation);
        Vector3_Store(item->position, position);
        if (item->listener && item->listener->Touched())
        {
            if (item->listener->isPlayerTouch)
            {
                void* const body = item->listener->Touched();
                if (auto* who = static_cast<Entity*>(HavokEntity_UserData(body)))
                {
                    if (HavokEntity_HasProperty(body, kPropertyVehicle))
                        who = Vehicle_GetDriver(who);
                    if (item->effect)
                    {
                        EffectManager_RemoveEffect(world->effectManager, item->effect);
                        item->effect = nullptr;
                    }
                    Collectable_OnItemTaken(entity, who, &position, index);
                }
                take(item);
                continue;
            }
            PlayImpact(entity, item, world, position);
            item->listener->Reset();
        }
        if ((item->idAndFlags & kCollectableKeyframed) && !IsKeyframedOrFixed(item->body))
        {
            if (own.kind == kKindHidden)
            {
                Collectable_OnItemTaken(entity, nullptr, &position, index);
                take(item);
                continue;
            }
            item->idAndFlags = (item->idAndFlags & 0xFFFAFFFF) | kCollectableMoved;
        }
        if (!(item->idAndFlags & kCollectableKeyframed))
        {
            if (item->effect)
                item->effect->placedPosition = position;
            UpdateInWater(entity, item, position, world->water);
        }
        ++item;
    }
}

// 0x821BD1A0
void LevelScript_RemovePartHandles(LevelScript* script, void* entity)
{
    const ScriptHandle* const handle = ScriptHandles_Find(&script->handles, entity, 0);
    if (!handle)
        return;
    // The handles to remove, kept until the walk is over.
    FixedPool found;
    FixedPool_Init(&found, sizeof(ScriptHandle*), 100);
    ScriptHandleCursor parts;
    for (ScriptHandle* entry = ScriptHandles_IterFirstOfType(&script->handles, &parts, kPartPool); entry;
         entry = ScriptHandles_IterNextOfType(&script->handles, &parts))
    {
        if (entry->objectPart.ownerHandleId != handle->id)
            continue;
        if (auto** const slot = static_cast<ScriptHandle**>(FixedPool_Alloc(&found)))
            *slot = entry;
    }

    ArenaCursor cursor = {&found.arena.first, nullptr};
    ScriptHandle* const* slot = nullptr;
    if (found.arena.first.start && found.arena.first.start < found.arena.first.cur)
    {
        cursor.element = found.arena.first.start - found.elementSize;
        slot = reinterpret_cast<ScriptHandle* const*>(FixedPool_NextUsedBlock(&found, &cursor));
    }
    for (; slot; slot = reinterpret_cast<ScriptHandle* const*>(FixedPool_NextUsedBlock(&found, &cursor)))
        ScriptHandles_Remove(&script->handles, *slot);
    ChunkedArena_Free(&found.arena);
}

// 0x82530410
void LevelScript_UpdatePartHandle(LevelScript* script, void* entity, int32_t index,
                               const WorldDrawEntry* entry)
{
    const ScriptHandle* const handle = ScriptHandles_Find(&script->handles, entity, 0);
    if (!handle)
        return;
    void* const key = PartKey(handle, index);
    ScriptHandle* part = ScriptHandles_Find(&script->handles, key, kPartHandle);
    if (!part)
    {
        part = ScriptHandles_Add(&script->handles, key, kPartHandle, kPartPool);
        part->objectPart.modelAsset = entry->model->assetId;
        part->objectPart.position = entry->frames->r[3];
        part->objectPart.rotation = Quat_Normalize(Quat_FromMatrix(*entry->frames));
        part->objectPart.ownerHandleId = handle->id;
        std::memcpy(part->objectPart.tintAndOpacity, entry->tint, sizeof(entry->tint));
        std::memcpy(part->objectPart.tintAndOpacity + 0xC, &entry->tintAlpha, sizeof(entry->tintAlpha));
        std::memcpy(part->objectPart.tintAndOpacity + 0x10, entry->color, sizeof(entry->color));
        LevelScript_RecordSpawnObject(script, part);
        ScriptHandleKind_SendCurrentTransform(part->kindId, script, part, false);
    }
    part->objectPart.position = entry->frames->r[3];
    part->objectPart.rotation = Quat_Normalize(Quat_FromMatrix(*entry->frames));
}
