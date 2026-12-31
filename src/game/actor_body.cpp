#include "game/actor_body.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "assets/d3d_texture.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/actor_body_events.h"
#include "game/actor_body_physics.h"
#include "game/actor_body_points.h"
#include "game/actor_body_rigid.h"
#include "game/actor_drone.h"
#include "game/actor_parts.h"
#include "game/anim_player.h"
#include "game/animation.h"
#include "game/asset_handlers.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/object_grid.h"
#include "game/player_stats.h"
#include "game/replay_recorder.h"
#include "game/script_conditions.h"
#include "game/state_common.h"
#include "game/world_effects.h"
#include "game/worlds.h"
#include "libraries/havok.h"

using namespace actor_state;

namespace
{
constexpr float kTwoPi = 6.2831855f;
constexpr float kThawTime = 1.5f;     // how long it takes to freeze and to thaw
constexpr float kFrozenValue = 0.9f;  // the frost on its model once it's frozen
constexpr int32_t kNoBone = 255;      // ActorBody::spinBone
constexpr int kModelBoundsSlot = 5;   // ModelChunks 0x14
constexpr int kModelBonesSlot = 6;    // ModelChunks 0x18
constexpr int kModelSphereSlot = 10;  // ModelChunks 0x28
constexpr uint32_t kSphereTarget = 2; // an entry's flag: the body is a target
constexpr uint32_t kAllCounters = 63;
constexpr uint32_t kHumanProperty = 0x200D; // the Havok property of an actor's body
constexpr uint32_t kAssetStateSize = sizeof(ActorBodyStateEntry);
static_assert(kAssetStateSize == 0x88);
constexpr Vec4 kZero{0.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kIdentityRotation{0.0f, 0.0f, 0.0f, 1.0f};

// The axes a bone can spin about, by the params' spinAxis.
const float kBoneSpinAxes[13][3] = {{0.0f, 1.0f, 0.0f},      {1.0f, 0.0f, 0.0f},      {-1.0f, 0.0f, 0.0f}, // 0x82D9E098
                                   {0.0f, 1.0f, 0.0f},      {0.0f, -1.0f, 0.0f},     {0.0f, 0.0f, 1.0f},
                                   {0.0f, 0.0f, -1.0f},     {0.0f, 0.7071f, 0.7071f}, {0.7071f, 0.7071f, 0.0f},
                                   {0.0f, 0.7071f, -0.7071f}, {-0.7071f, 0.7071f, 0.0f},
                                   {0.0f, 0.9744f, -0.225f}, {0.0f, 0.8829f, -0.4695f}};

// Turns a bone about the body's spinAxis by its spinAngle, in place of its animation; vtable 0x82000B44.
// The Xbox hands it the address of spinAxis, the port the body.
class BodySpinHook final : public AnimBoneHook
{
public:
    void PlaceBone(const RenderGraph* graph, uint32_t bone, void* context, const Matrix44* parent,
             const Matrix44* local, Matrix44* out) const override; // 0x821CF560
};
const BodySpinHook kBodySpinHook{}; // 0x82D9E134

const ModelInstance* Model(const Entity* entity)
{
    return reinterpret_cast<const ModelInstance*>(entity->model);
}

// A chunk of the entity's model, or null.
const uint8_t* ModelChunk(const Entity* entity, int slot)
{
    const ModelInstance* const model = Model(entity);
    if (!model || !model->asset)
        return nullptr;
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
    return static_cast<const uint8_t*>(chunks->chunks[slot]);
}

AnimPlayer* PlayerOf(Entity* entity)
{
    if (!entity->animPlayer)
        entity->animPlayer = AnimPlayer_Create(reinterpret_cast<ModelInstance*>(entity->model));
    return entity->animPlayer;
}

const ActorPartClass* PartClass(const Object* part)
{
    return static_cast<const ActorPartClass*>(part->objectClass);
}

void DestroyParts(ActorBody* body)
{
    if (body->move)
    {
        Object_DestroyAndFree(body->move);
        body->move = nullptr;
    }
    if (body->stateObject)
    {
        Object_DestroyAndFree(body->stateObject);
        body->stateObject = nullptr;
    }
    body->stateEntry = nullptr;
    body->state = 0;
}

void ReleaseStates(ActorBody* body)
{
    if (!body->states.states)
        return;
    Asset_Release(const_cast<ActorBodyStateEntry*>(body->states.states));
    body->states.states = nullptr;
    body->states.count = 0;
    body->stateEntry = nullptr;
}

// Ends the effect flag 31 shows.
void KillDizzyEffect(ActorBody* body)
{
    if (!body->dizzyEffect)
        return;
    WorldMessage message;
    WorldMessage_Init(&message, kObjMsgEffectKill);
    body->dizzyEffect->HandleMessage(&message);
    body->dizzyEffect = nullptr;
}

void ClearIf(Entity*& entity, const void* object)
{
    if (entity == object)
        entity = nullptr;
}

// Forgets the body of a hit, or any with a null one.
void ForgetBody(CastHit* hit, const void* rigidBody)
{
    if (!hit->isHit || (rigidBody && hit->body != rigidBody))
        return;
    hit->body = nullptr;
    hit->part = 0;
    hit->shapeKey = 0;
}

void ShowFrost(Entity* entity, const GameWorld* world, float value)
{
    Entity_SetModelOverlay(entity, world->objectHolder->iceOverlay, world->objectHolder->iceNormalMap, value);
}

// The Xbox reads through an entity without animation slots.
void SetAnimSpeed(Entity* entity, float speed)
{
    const int32_t count = entity->animSlots ? static_cast<int32_t>(entity->animSlots->slotCount) : 0;
    for (int32_t i = 0; i < count; ++i)
        Avatar_SetAnimLayerSpeed(entity, i, speed);
}

void StopFrozenEffect(ActorBody* body)
{
    if (!body->frozenEffect)
        return;
    body->frozenEffect->endsWithTime = 1;
    body->frozenEffect = nullptr;
}

int32_t StateIfAny(const ActorBody* body, int32_t state)
{
    return body->states.states && actorBody_FindState(&body->states, state) ? state : 0;
}

// With a target in its mind and no flag 97 the body's alert state, else the other one.
int32_t AlertState(const ActorBody* body, int32_t alert, int32_t other)
{
    const ActorMind* const mind = body->entity->mind;
    if (!mind || !mind->facesJumpPoint || !StateIfAny(body, alert) || Flag(body, kActorBodyFlagSupressAlert))
        return other;
    return alert;
}
} // namespace

// 0x821CF560
void BodySpinHook::PlaceBone(const RenderGraph*, uint32_t, void* context, const Matrix44* parent, const Matrix44* local,
                       Matrix44* out) const
{
    const auto* const body = static_cast<const ActorBody*>(context);
    float sine;
    float cosine;
    Math_SinCosWrapped(&sine, &cosine, body->spinAngle);
    const Vec4 axis{body->spinAxis[0], body->spinAxis[1], body->spinAxis[2], 0.0f};
    const Matrix44 turn = Matrix44_RotationNormal(axis, sine, cosine);
    Matrix44 place;
    Matrix_Translation(&place, local->r[3].x, local->r[3].y, local->r[3].z);
    Matrix44 own;
    Matrix_MultiplyReversed(&place, &turn, &own);
    Matrix_MultiplyReversed(parent, &own, out);
}

// 0x822797D8
const ObjectClass* ActorBody_GetClass()
{
    static const ActorBodyClass objectClass = []
    {
        ActorBodyClass table{};
        actorBody_InitClass(&table);
        return table;
    }();
    return &objectClass;
}

// 0x82279820
void actorBody_InitClass(ActorBodyClass* table)
{
    table->getSize = actorBody_GetSize;
    table->init = actorBody_Init;
    table->destroy = actorBody_Destroy;
    table->handleMessage = actorBody_HandleMessage;
    table->createNetObject = nullptr;
    table->step = actorBody_Step;
    table->endStep = actorBody_EndStep;
    table->move = ObjectClass_ReturnOne;
    table->moveUncollided = ObjectClass_ReturnOne;
    table->lateStep = actorBody_LateStep;
    table->getStandState = actorBody_GetStandState;
    table->getWalkState = actorBody_GetWalkState;
    table->getStunnedState = actorBody_GetStunnedState;
    table->getDizzyState = actorBody_GetDizzyState;
    table->getCheerState = actorBody_GetCheerState;
    table->getCringeState = actorBody_GetCringeState;
    table->getShuffleState = actorBody_GetShuffleState;
    table->getKnockDownState = actorBody_GetKnockDownState;
    table->getDroneWaitState = actorBody_GetDroneWaitState;
    table->getDroneCheerState = actorBody_GetDroneCheerState;
    table->getBurstFromWallState = actorBody_GetBurstFromWallState;
}

// 0x822797C0
void actorBody_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(ActorBody);
    sizes->paramsSize = sizeof(ActorBodyParams);
}

// 0x8227BBF8
int32_t actorBody_Init(Object* object, const ObjCreateParams* createParams)
{
    auto* const body = static_cast<ActorBody*>(object);
    const auto* const params = static_cast<const ActorBodyParams*>(createParams);
    Entity* const entity = reinterpret_cast<Entity*>(Caff_Pointer(params->entity));
    body->entity = entity;
    body->scaleVariation = params->scaleVariation;
    body->height = params->height;
    body->radius = params->radius;
    body->effectRadiusScale = params->effectRadiusScale;
    body->unk71C = params->unk1CC;
    body->unk720 = 2;
    body->physicsKind = params->physicsKind;
    actorBody_InitCapsuleBounds(body);

    body->cameraModeOverride = 0;
    body->cameraMode = 1;
    body->unkE8 = 0;
    body->dizzyEffectTexture = params->dizzyEffectTexture;
    body->maxHealth = body->health;
    body->sizeKind = params->sizeKind;
    body->flagCount = 103;
    body->flagByteCount = 13;
    body->flags = &body->flagBytes;
    body->velocityGain = 10.0f;
    body->maxAcceleration = 500.0f;
    body->accelerationPushCount = 0;
    body->gravityScale = -70.0f;
    body->stoodStill = 0;
    body->minVelocityY = -40.0f;
    body->speedScale = 1.0f;
    body->speedLimitScale = 1.0f;
    body->carrySpeedScale = 1.0f;
    body->baseRunSpeed = 10.0f;
    body->runSpeed = 10.0f;
    body->swimSpeed = 10.0f;
    body->surfaceSwimSpeed = 10.0f;
    body->velocityHistory = {};
    body->leftStickByCamera = 0;
    body->rightStickByCamera = 0;
    body->eventParticles = params->eventParticles;
    body->underwaterEventParticles = params->underwaterEventParticles;
    actorBody_LoadStates(body, params);

    body->reachPastRadius = params->reachPastRadius;
    body->unk84 = params->unk174;
    body->unk88 = params->unk178;
    body->targetFlags = params->targetFlags;
    body->hasTargetBox = params->hasTargetBox;
    body->attackDamageRow = -1;
    body->medium = 0;
    body->unk3D0 = 1;
    body->unk3D2 = params->unk183;
    body->checksDeepWater = static_cast<uint8_t>(params->checksDeepWater);
    body->deepWaterDepth = params->deepWaterDepth;
    body->floatDepth = params->floatDepth;
    body->freezePhase = 0;
    body->thawSpeed = 1.0f;
    body->animationSpeedBefore = -1.0f;
    body->hasRecoveredFromHit = 1;
    if (params->hitReactionsAsset)
        body->hitReactions = static_cast<ActorHitReactions*>(Asset_Get(&params->hitReactionsAsset, 0));
    body->attackPoints = actorBody_CreateAttackPoints(entity);
    Vector3_Store(body->lastFloorPosition, entity->position);
    body->facedPosition = kZero;
    for (int i = 0; i < 6; i += 2)
    {
        float* const record = body->turnRecords[body->turnRecordIndex + i];
        record[0] = 0.55850536f;
        record[1] = 13.962634f;
        record[2] = 10.0f;
    }
    body->turnsByRecords = 1;
    body->floorSurface = 0;
    body->unk6A8 = params->unk1C8;
    body->fxObjectType = params->fxObjectType[0] ? ObjType_FindByName(params->fxObjectType) : entity->tag;
    body->counterHoldTime = params->counterHoldTime;
    actorBody_InitSpinningBone(body, params);
    if (body->physicsKind == 1)
    {
        actorBody_CreateMover(body, params);
        body->radius = params->radius;
        body->height = params->radius * 2.0f;
    }
    if (!body->physicsKind)
    {
        ++entity->noCarryCount;
        entity->collisionFlags |= 0x400;
    }
    return 1;
}

// 0x8227C0F8
void actorBody_InitCapsuleBounds(ActorBody* body)
{
    Entity* const entity = body->entity;
    const uint8_t* const bounds = ModelChunk(entity, kModelBoundsSlot);
    if (!bounds)
        return;
    entity->radiusScale *= body->effectRadiusScale;
    if (body->physicsKind)
        return;
    float centre[3];
    std::memcpy(centre, bounds + 0x14, sizeof(centre));
    const Vec4 base{centre[0], centre[1], centre[2], 0.0f};
    const float height = body->height;
    const float radius = body->radius;
    std::memcpy(entity->gridShapeBase, &base, sizeof(base));
    entity->capsuleBase = Vec4{0.0f, centre[1], 0.0f, 0.0f};
    entity->capsuleAxis = Vec4{0.0f, height, 0.0f, 0.0f};
    entity->capsuleRadius = radius;
    entity->localBoxMin = Vec4{-radius, centre[1], -radius, 0.0f};
    entity->localBoxMax = Vec4{radius, centre[1] + height, radius, 0.0f};
}

// 0x8227C638
void actorBody_LoadStates(ActorBody* body, const ActorBodyParams* params)
{
    if (params->statesAsset)
    {
        DestroyParts(body);
        ReleaseStates(body);
        void* const data = Asset_Get(&params->statesAsset, 0);
        body->states.states = static_cast<const ActorBodyStateEntry*>(data);
        if (data)
            body->states.count = Asset_GetSize(data) / kAssetStateSize;
    }
    body->startState = StateByName(params->startStateName);
    body->airStartState = StateByName(params->airStartStateName);
    body->insertState = body->startState;
    body->waterStartState = StateByName(params->waterStartStateName);
}

// 0x8227CB68. The Xbox reads through a model that isn't there.
void actorBody_InitSpinningBone(ActorBody* body, const ActorBodyParams* params)
{
    if (!params->spinAxis)
    {
        std::memcpy(body->spinAxis, kBoneSpinAxes[0], sizeof(body->spinAxis));
        body->spinBone = kNoBone;
        body->spinSpeed = 0.0f;
        body->spinAngle = 0.0f;
        return;
    }
    std::memcpy(body->spinAxis, kBoneSpinAxes[params->spinAxis], sizeof(body->spinAxis));
    const uint8_t* const bones = ModelChunk(body->entity, kModelBonesSlot);
    body->spinBone = bones ? bones[params->spinBone] : kNoBone;
    body->spinSpeed = params->spinsPerSecond * kTwoPi;
    body->spinAngle = Random() * kTwoPi;
    if (body->spinBone == kNoBone)
        return;
    if (AnimPlayer* const player = PlayerOf(body->entity))
        AnimPlayer_HookBone(player, static_cast<uint16_t>(body->spinBone), &kBodySpinHook, body);
}

// 0x8227BF60
void actorBody_Destroy(Object* object)
{
    auto* const body = static_cast<ActorBody*>(object);
    if (ActorCapsule* const physics = body->capsule)
    {
        if (physics->carry)
        {
            Mem_Free(physics->carry);
            physics->carry = nullptr;
        }
        Mem_Free(physics);
        body->capsule = nullptr;
    }
    if (ActorAttackPoints* const points = body->attackPoints)
    {
        points->points = nullptr;
        points->pointCount = 0;
        InlineArray_Free(&points->hits);
        if (points->deferredRemovals)
        {
            Mem_Free(points->deferredRemovals);
            points->deferredRemovals = nullptr;
        }
        Mem_Free(points);
        body->attackPoints = nullptr;
    }
    if (body->hitReactions)
    {
        Asset_Release(body->hitReactions);
        body->hitReactions = nullptr;
    }
    KillDizzyEffect(body);
    if (body->spinBone != kNoBone)
    {
        if (AnimPlayer* const player = PlayerOf(body->entity))
        {
            if (player->hookCount)
                AnimPlayer_UnhookBone(player, static_cast<uint16_t>(body->spinBone));
            body->spinBone = kNoBone;
        }
    }
    if (body->physicsKind == 1)
    {
        actorBody_ReleaseRigidBody(body);
        Mem_Free(body->mover);
        body->mover = nullptr;
    }
    DestroyParts(body);
    ReleaseStates(body);
}

// 0x82227060
void actorBody_HandleMessage(Object* object, void* data)
{
    auto* const body = static_cast<ActorBody*>(object);
    if (body->stateObject)
        body->stateObject->objectClass->handleMessage(body->stateObject, data);
    if (body->move)
        body->move->objectClass->handleMessage(body->move, data);

    Entity* const entity = body->entity;
    ActorCapsule* const physics = body->capsule;
    switch (static_cast<const WorldMessage*>(data)->type)
    {
    case kObjMsgAvatarAnimationEvent:
        actorBody_HandleAnimationEvent(body, static_cast<const StateAnimationEventMessage*>(data));
        break;
    case kObjMsgAvatarMoveToPosition:
    {
        const auto* const message = static_cast<const ActorMoveToMessage*>(data);
        if (physics)
        {
            physics->targetOffset = kZero;
            physics->offset = kZero;
            physics->targetTurn = kIdentityRotation;
            physics->turn = kIdentityRotation;
        }
        if (body->regeneratesHealth)
            actorBody_SetFullHealth(body, body->maxHealth);
        actorBody_DropStateAndMove(body);
        entity->animWeight = 0.0f;
        entity->hasAnimWeight = 1;
        if (const int32_t state = actorState_GetStandState(body))
            actorBody_ChangeState(body, state);
        Entity_SetPositionAndAngles(entity, &message->position, message->angles);
        if (message->movesResetPlace)
        {
            Vector3_Store(entity->placedPosition, message->position);
            std::memcpy(entity->placedAngles, message->angles, sizeof(message->angles));
        }
        break;
    }
    case kObjMsgAvatarSceneInsert:
        actorBody_OnSceneInsert(body);
        break;
    case kObjMsgActorNoLongerInvulnerable:
        if (body->attackPoints)
            actorBody_ForgetAttackPointHit(body->attackPoints, static_cast<const StateEntityMessage*>(data)->entity);
        break;
    case kObjMsgActorReset:
    {
        const Vec4 position{entity->placedPosition[0], entity->placedPosition[1], entity->placedPosition[2], 0.0f};
        float angles[3];
        std::memcpy(angles, entity->placedAngles, sizeof(angles));
        Entity_SetPositionAndAngles(entity, &position, angles);
        body->stunnedCount = 0;
        body->attackingCount = 0;
        actorBody_SetFullHealth(body, body->maxHealth);
        ClearFlag(body, kActorBodyFlagIsDying);
        if (body->startState)
            actorBody_ChangeState(body, body->startState);
        break;
    }
    case kObjMsgActorSetNoAttackTimer:
        body->noAttackTime = static_cast<const WorldMessageNoAttackTimer*>(data)->time;
        break;
    case kObjMsgSceneAvatarInserted:
        if (body->attackPoints && body->attackPoints->activeCount > 0)
            actorBody_AddAttackPointHit(body->attackPoints, entity,
                                    static_cast<const WorldMessageAvatarInserted*>(data)->object);
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const auto* const message = static_cast<const WorldMessageAvatarInserted*>(data);
        void* const removed = message->object;
        if (physics)
        {
            ClearIf(physics->stepPusher, removed);
            ClearIf(physics->decayingPusher, removed);
        }
        for (CastHit& hit : body->contacts)
        {
            if (hit.entity == removed)
                hit.entity = nullptr;
        }
        if (body->attackPoints)
            actorBody_ForgetAttackPointHit(body->attackPoints, removed);
        ClearIf(body->blamedEntity, removed);
        ClearIf(body->attackingActor, removed);
        ClearIf(body->flipper, removed);
        ClearIf(body->attacker, removed);
        if (physics && physics->ground.entity == removed)
            physics->ground.entity = nullptr;
        if (removed == entity && physics)
        {
            EntityBodyHuman_StopCarrying(physics);
            EntityBodyHuman_StopCarrying(physics);
            if (physics->characterBody)
            {
                WorldPhysics_RemoveBody(&message->world->physics, message->world, physics->characterBody->rigidBody, 1);
                HavokReferencedObject_RemoveReference(physics->characterBody);
                physics->characterBody = nullptr;
            }
        }
        break;
    }
    case kObjMsgSceneRigidBodyRemoved:
    {
        const void* const removed = static_cast<const WorldMessageRigidBody*>(data)->body;
        for (CastHit& hit : body->contacts)
            ForgetBody(&hit, removed);
        if (physics)
            ForgetBody(&physics->ground, removed);
        break;
    }
    case kObjMsgObjectGetHealth:
        static_cast<WorldMessageHealth*>(data)->health = body->maxHealth == 0.0f ? 1.0f : body->health / body->maxHealth;
        return;
    default:
        break;
    }
    if (body->physicsKind == 1)
        actorBody_HandleMoverMessage(body, data);
}

// 0x82227D40
void actorBody_Step(Object* object, Entity* entity, GameWorld* world, WorldPad* pad)
{
    auto* const body = static_cast<ActorBody*>(object);
    if (!Flag(body, kActorBodyFlagIsDizzy))
        KillDizzyEffect(body);
    else if (!body->dizzyEffect && body->dizzyEffectTexture)
        body->dizzyEffect = new CirclingSpritesEffect(body->entity->world, body->entity, &body->dizzyEffectTexture, 3);

    if (body->wantsDamageEffects != body->damageEffectsShown)
    {
        body->damageEffectsShown = body->wantsDamageEffects;
        if (world->effectManager)
        {
            const ModelInstanceEffects* const effects = &Model(entity)->effects;
            for (Effect* effect = LocatorList_FindByName(effects, "damaged"); effect;
                 effect = LocatorList_FindNextByName(effects, "damaged", effect))
            {
                if (body->damageEffectsShown)
                    Effect_Activate(effect);
                else
                    Effect_Deactivate(effect);
            }
        }
    }
    if (body->physicsKind == 1)
        actorBody_PlayImpactCallout(body);
    else if (!body->physicsKind && body->capsule)
        body->capsule->trigger = Sample(pad).rightTrigger;
    if (body->stateObject)
        PartClass(body->stateObject)->step(body->stateObject, body, entity, world, pad);
    if (body->move)
        PartClass(body->move)->step(body->move, body, entity, world, pad);
}

// 0x822100E8
void actorBody_EndStep(Object* object, Entity* entity, GameWorld* world)
{
    auto* const body = static_cast<ActorBody*>(object);
    Entity* const own = body->entity;
    float turn[3];
    if (Entity_GetRootTurn(own, turn))
    {
        float angles[3];
        Entity_GetWorldAngles(own, angles);
        for (int i = 0; i < 3; ++i)
            turn[i] += angles[i];
        Entity_SetAngles(own, turn, 0);
    }
    const ModelInstance* const model = Model(entity);
    if (model && model->asset && entity->targetBox)
    {
        TargetShape shape;
        Vec4 velocity;
        if (const Entity* const parent = Entity_GetParent(entity))
        {
            velocity = parent->velocity;
            Entity_GetTargetShape(parent, &shape);
        }
        else
        {
            velocity = own->velocity;
            actorBody_GetTargetShape(body, &shape);
        }
        TargetBox_SetShape(entity->targetBox, &shape, &velocity);
    }

    const float ownStep = own->frameTime;
    if (body->invulnerableReleaseDelay != 0.0f)
    {
        body->invulnerableReleaseDelay = CountDown(body->invulnerableReleaseDelay, ownStep);
        if (body->invulnerableReleaseDelay == 0.0f)
            actorBody_RemoveInvulnerability(body, kAllCounters);
    }
    body->recentHitTime -= entity->frameTime;
    if (body->recentHitTime < 0.0f)
        body->recentHitCount = 0;
    actorBody_UpdateFreezing(body, entity, world);
    actorBody_UpdateIsUnderwater(body, entity);
    if (Flag(body, kActorBodyFlagIsOnTheFloor))
        Vector3_Store(body->lastFloorPosition, entity->position);

    const EntityGroupPauses& pause = own->world->holds;
    if (body->noAttackTime != 0.0f && !pause.holdCounts[1] && pause.releaseTimers[1] <= 0.0f)
        body->noAttackTime = CountDown(body->noAttackTime, ownStep);
    if (body->holdsCounters && !body->counterHoldCount)
    {
        if (body->counterHoldTimeLeft != 0.0f)
            body->counterHoldTimeLeft = CountDown(body->counterHoldTimeLeft, ownStep);
        if (body->counterHoldTimeLeft == 0.0f)
        {
            actorBody_RemoveInvulnerability(body, kAllCounters);
            body->holdsCounters = 0;
        }
    }
    if (body->timersRun)
    {
        int32_t running = 0;
        const auto step = [&](float& left)
        {
            if (left == 0.0f)
                return;
            left = CountDown(left, ownStep);
            if (left > 0.0f)
                running = 1;
        };
        for (float& left : body->abilityDelays)
            step(left);
        step(body->noInputTime);
        body->timersRun = running;
    }
    if (body->spinBone != kNoBone)
    {
        const float turns = (ownStep * body->spinSpeed + body->spinAngle) * 0.15915494f;
        body->spinAngle = static_cast<float>((turns - static_cast<float>(static_cast<int64_t>(turns))) *
                                          6.283185482025146);
    }
    if (!body->regeneratesHealth)
        return;
    if (body->regenerationDelay != 0.0f)
        body->regenerationDelay = CountDown(body->regenerationDelay, entity->frameTime);
    if (body->regenerationDelay == 0.0f && !body->holdsRegeneration)
    {
        const float time = body->isRecovering ? 4.0f : body->regenerationTime > 0.0f ? body->regenerationTime : 1.5f;
        float rate = body->maxHealth / time;
        if (body->regeneratesFaster)
            rate *= 2.5f;
        body->health = std::min(entity->frameTime * rate + body->health, body->maxHealth);
        if (body->isRecovering && body->health == body->maxHealth)
        {
            actorBody_RemoveInvulnerability(body, kAllCounters);
            body->isRecovering = 0;
        }
    }
    body->regeneratesFaster = 0;
}

// 0x82205C50
void actorBody_LateStep(Object* object, Entity* entity, GameWorld* world)
{
    auto* const body = static_cast<ActorBody*>(object);
    if (body->move)
        PartClass(body->move)->lateStep(body->move, body, entity, world);
    if (body->stateObject)
        PartClass(body->stateObject)->lateStep(body->stateObject, body, entity, world);
}

// 0x8227C960
int32_t actorBody_GetStandState(Object* object)
{
    return AlertState(static_cast<const ActorBody*>(object), 119, 118);
}

// 0x8227C9E8
int32_t actorBody_GetWalkState(Object* object)
{
    return AlertState(static_cast<const ActorBody*>(object), 147, 146);
}

// 0x8227CA70
int32_t actorBody_GetStunnedState(Object*)
{
    return 121;
}

// 0x8227CA78
int32_t actorBody_GetDizzyState(Object*)
{
    return 30;
}

// 0x8227CA80
int32_t actorBody_GetCheerState(Object* object)
{
    return StateIfAny(static_cast<const ActorBody*>(object), 16);
}

// 0x8227CAC8
int32_t actorBody_GetCringeState(Object* object)
{
    return StateIfAny(static_cast<const ActorBody*>(object), 23);
}

// 0x8227CB10
int32_t actorBody_GetShuffleState(Object* object)
{
    return StateIfAny(static_cast<const ActorBody*>(object), 111);
}

// 0x8227CB60
int32_t actorBody_GetKnockDownState(Object*)
{
    return 89;
}

// 0x826E0D08
int32_t actorBody_GetDroneWaitState(Object*)
{
    return 42;
}

// 0x8227CB58
int32_t actorBody_GetDroneCheerState(Object*)
{
    return 41;
}

int32_t actorBody_GetBurstFromWallState(Object*)
{
    return 13;
}

// 0x82235430
int32_t actorBody_GetTargetShape(const ActorBody* body, TargetShape* shape)
{
    const Entity* const entity = body->entity;
    const float scale = entity->modelScale * entity->scaleZ;
    shape->kind = 4;
    shape->unk04 = 64;
    shape->unk08 = 1;
    shape->base = Vec4{entity->position.x + entity->capsuleBase.x * scale, entity->position.y + entity->capsuleBase.y * scale,
                        entity->position.z + entity->capsuleBase.z * scale, entity->position.w + entity->capsuleBase.w * scale};
    shape->axis = Vec4{0.0f, entity->modelScale * body->height * entity->scaleY, 0.0f, 0.0f};
    shape->radius = entity->modelScale * body->radius * entity->scaleZ;
    return shape->unk04;
}

// 0x82227B68
void actorBody_UpdateIsUnderwater(ActorBody* body, Entity* entity)
{
    if (!body->checksDeepWater && !body->waterWatchCount)
        return;
    float depth = body->deepWaterDepth;
    float height = entity->position.y;
    if (Flag(body, kActorBodyFlagIsInVehicleSeat))
    {
        depth *= 0.05f;
        const Entity* const own = body->entity;
        const float up = own->modelScale * body->height * own->scaleY * 0.2f;
        height = up * entity->transform.r[1].y + entity->transform.r[3].y;
    }
    const CastHit& water = body->contacts[2];
    if (Flag(body, kActorBodyFlagSupressWater) || !water.isHit || height >= water.position.y)
    {
        body->isUnderwater = 0;
        return;
    }
    // It stays under until it's 0.4 higher than where it went under.
    const float limit = water.position.y - depth + (body->isUnderwater ? 0.1f : -0.3f);
    body->isUnderwater = height < limit;
}

// 0x8227AD48
void Entity_SetModelOverlay(Entity* entity, const void* overlay, const void* normalMap, float value)
{
    D3DTexture* overlayTexture;
    D3DTexture* normalTexture;
    TextureResource_D3DTexture(static_cast<const TextureAsset*>(overlay), &overlayTexture);
    TextureResource_D3DTexture(static_cast<const TextureAsset*>(normalMap), &normalTexture);
    const ModelInstance* const model = Model(entity);
    if (!model)
        return;
    model->renderGraph->overlayAmount = value;
    model->renderGraph->overlayTexture = overlayTexture;
    model->renderGraph->overlayNormalTexture = normalTexture;
}

// 0x8227ADC8
void actorBody_SetFreezePhase(ActorBody* body, int32_t state)
{
    Entity* const entity = body->entity;
    body->freezePhase = state;
    switch (state)
    {
    case 0:
        ShowFrost(entity, entity->world, 0.0f);
        StopFrozenEffect(body);
        break;
    case 1:
        StopFrozenEffect(body);
        body->frozenEffect = new FxEffectFrozen(entity->world, entity, body->frozenTimeLeft);
        body->freezeTimeLeft = kThawTime;
        if (!entity->animSlots)
        {
            body->animationSpeedBefore = 0.0f;
        }
        else
        {
            const Animation* const animation = PrimaryAnimation(entity);
            body->animationSpeedBefore = animation ? AnimClip_GetSpeed(&animation->clip) : 1.0f;
        }
        break;
    case 3:
        body->thawTimeLeft = kThawTime;
        SetAnimSpeed(entity, body->animationSpeedBefore);
        body->animationSpeedBefore = -1.0f;
        break;
    default:
        break;
    }
}

// 0x82206948
void actorBody_UpdateFreezing(ActorBody* body, Entity* entity, GameWorld* world)
{
    const float step = entity->frameTime;
    switch (body->freezePhase)
    {
    case 1:
    {
        body->freezeTimeLeft = CountDown(body->freezeTimeLeft, step);
        body->frozenTimeLeft = CountDown(body->frozenTimeLeft, body->thawSpeed * step);
        const float frost = Math_Remap(body->freezeTimeLeft, 0.0f, kThawTime, kFrozenValue, 0.0f);
        ShowFrost(entity, world, frost);
        SetAnimSpeed(entity, Math_Remap(frost, 0.0f, kFrozenValue, body->animationSpeedBefore, 0.0f));
        body->frozenEffect->timeLeft = body->frozenTimeLeft + kThawTime;
        if (body->freezeTimeLeft <= 0.0f)
            body->freezePhase = 2;
        break;
    }
    case 2:
        body->frozenTimeLeft = CountDown(body->frozenTimeLeft, step * body->thawSpeed);
        ShowFrost(entity, world, kFrozenValue);
        body->frozenEffect->timeLeft = body->frozenTimeLeft + kThawTime;
        if (body->frozenTimeLeft <= 0.0f)
            actorBody_SetFreezePhase(body, 3);
        break;
    case 3:
        body->thawTimeLeft = CountDown(body->thawTimeLeft, step);
        ShowFrost(entity, world, Math_Remap(body->thawTimeLeft, 0.0f, kThawTime, 0.0f, kFrozenValue));
        if (body->thawTimeLeft <= 0.0f)
            actorBody_SetFreezePhase(body, 0);
        break;
    default:
        break;
    }
    body->thawSpeed = 1.0f;
}

// 0x8227C298
void actorBody_OnSceneInsert(ActorBody* body)
{
    Entity* const entity = body->entity;
    if (body->scaleVariation > 0.0f)
    {
        const float vary = body->scaleVariation / entity->modelScale;
        const float by = (vary - -vary) * Random() + -vary + 1.0f;
        const Vec4 scale{entity->scaleX * by, entity->scaleY * by, entity->scaleZ * by, entity->scaleW * by};
        Entity_SetScaleVector(entity, &scale, 0);
    }
    const WorldTypeSettings& types = entity->world->typeSettings;
    for (int32_t i = 0; i < types.noAttackTimeCount; ++i)
    {
        if (types.noAttackTimes[i].objectType == entity->tag)
        {
            body->noAttackTime = types.noAttackTimes[i].time;
            break;
        }
    }
    if (body->hasTargetBox)
        actorBody_AddTargetBox(body);
    if (entity->rigidBody)
        hkpWorldObject_AddProperty(entity->rigidBody, kHumanProperty, 1);
    if (body->capsule)
    {
        const Vec4 position = entity->wantedPosition;
        actorBody_CreateCapsuleRigidBody(entity->world, body->capsule, &position);
    }
    entity->wantedPosition = entity->position;
    actorBody_KeepFacing(body);

    uint32_t flags = 0;
    if (const uint8_t* const spheres = ModelChunk(entity, kModelSphereSlot))
    {
        int32_t count;
        std::memcpy(&count, spheres, sizeof(count));
        const uint8_t* entry = spheres + 8;
        for (int32_t i = 0; entry && i < count; ++i)
        {
            uint32_t own;
            std::memcpy(&own, entry + 4, sizeof(own));
            flags |= own;
            entry = entry[1] ? entry + entry[1] : nullptr;
        }
    }
    if (flags & kSphereTarget)
        actorBody_AddTargetBox(body);
    if (body->insertState)
        actorBody_ChangeState(body, body->insertState);
}

// 0x82279710
TargetBox* actorBody_AddTargetBox(ActorBody* body)
{
    TargetShape shape;
    actorBody_GetTargetShape(body, &shape);
    Entity* const entity = body->entity;
    return TargetBox_Create(&entity->world->targets, entity, 0, entity->unkBE2[1], body->targetFlags, &shape, 1,
                                entity->targetKind);
}

// 0x8227C768
void actorBody_DropStateAndMove(ActorBody* body)
{
    DestroyParts(body);
    body->previousBodyMode = body->bodyMode;
    body->bodyMode = 0;
    if (body->physicsKind == 1)
        body->mover->isPowered = body->bodyMode == 1 || body->bodyMode == 3 || body->bodyMode == 4;
}

// 0x821CD310
void Entity_SetPositionAndAngles(Entity* entity, const Vec4* position, const float* angles)
{
    Entity_SetAngles(entity, angles, 1);
    PlaceAt(entity, *position);
}
