#include "game/avatar_effects.h"

#include <algorithm>
#include <cstring>

#include "core/array.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/avatar_callouts.h"
#include "game/avatar_messages.h"
#include "game/avatar_projectile.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_showdown_town.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/frontend.h"
#include "game/level_elements.h"
#include "game/physics_audio.h"
#include "game/script_conditions.h"
#include "game/vehicle_messages.h"
#include "game/world_challenges.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"

// What many avatar classes share: the effects their callouts started, an explosion, and how hot a thing is.

using namespace avatars_misc;

namespace
{
constexpr uint8_t kKeyframedMotion = 6;
constexpr uint8_t kFixedMotion = 7;
constexpr uint32_t kPropertyMovingPart = 0x201E; // of a body
constexpr uint32_t kLayerNotPushed = 5;          // of its filter info
constexpr uint32_t kFilterLayer = 0x3F;
constexpr uint32_t kTakesEachHit = 2; // of an entity's collisionFlags
constexpr int32_t kContactExplosion = -2;
constexpr uint32_t kConditionPlayerTalkedToNpc = 16;
constexpr uint16_t kElementWithEntity = 33;
constexpr float kHitTime = 0.5f;

// Counts the time down to 0; whether some is left.
bool CountDown(float& time, float step)
{
    time = std::max(time - step, 0.0f);
    return time > 0.0f;
}

// Whether a liquid hit it in the last half second.
bool LiquidHit(HeatState* state, const Entity* entity)
{
    if (state->wasHitByLiquid)
        state->liquidHitTimeLeft = kHitTime;
    return CountDown(state->liquidHitTimeLeft, Entity_GetUnpausedFrameTime(entity));
}

bool FlameHit(HeatState* state, const Entity* entity)
{
    if (HasContactOfKind(entity, state->breathDamageRow))
        state->breathHitTimeLeft = kHitTime;
    return CountDown(state->breathHitTimeLeft, Entity_GetUnpausedFrameTime(entity));
}

// Tells the entity of the explosion's hit; whether it goes on the explosion's list.
bool ReachEntity(Explosion* explosion, Entity* entity, const CastHit* hit, const Vec4& impulse)
{
    Entity* const owner = explosion->owner;
    if (explosion->onReach)
        explosion->onReach(entity, owner);
    if (explosion->reachOverride)
    {
        explosion->reachOverride(entity, owner);
        return true;
    }
    VehicleMessageDamageArea message;
    WorldMessage_Init(&message, kVehicleMsgHitByDamageArea);
    message.centre = explosion->position;
    message.radius = explosion->currentRadius;
    message.damageRow = explosion->damageRow;
    message.damageScale = explosion->strengthShare;
    message.hitBlocks = &explosion->reachedBlocks;
    message.didHit = 0;
    SendTo(entity, &message);
    if (message.didHit)
        return false;
    Entity_RecordContact(entity, hit->body, hit->part, owner, nullptr, &hit->position, &hit->normal, hit->shapeKey, &impulse,
                        explosion->damageRow, explosion->contactFlags, nullptr, explosion->strengthShare);
    return true;
}
} // namespace

// 0x822ADC78
MovingPart* avatar_FindPhysicsPartsByName(Entity* entity, const char* name, InlineArray* out)
{
    for (MovingPart* part = InlineArray_Begin<MovingPart>(entity->movingPartList);
         part < InlineArray_End<MovingPart>(entity->movingPartList); ++part)
    {
        if (std::strcmp(HavokEntity_Name(part->body), name) != 0)
            continue;
        if (!out)
            return part;
        *static_cast<MovingPart**>(InlineArray_Push(out)) = part;
    }
    return nullptr;
}

// 0x82243EF0
int32_t Entity_IsAwaitedByScript(Entity* entity)
{
    const WorldScripts& stack = entity->world->scripts;
    const Array* const conditions = stack.stacks[stack.stackIndex].conditions;
    if (!conditions)
        return 0;
    const auto* const end = reinterpret_cast<const ScriptCondition*>(conditions->end);
    return std::any_of(reinterpret_cast<const ScriptCondition*>(conditions->begin), end,
                       [entity](const ScriptCondition& condition) {
                           return condition.type == kConditionPlayerTalkedToNpc && condition.firstArg.i == entity->tag;
                       });
}

// 0x822BAB60
float Entity_GetUnpausedFrameTime(const Entity* entity)
{
    const EntityGroupPauses& clock = entity->world->holds;
    const bool held = clock.holdCounts[1] || clock.releaseTimers[1] > 0.0f || clock.holdCounts[0] || clock.releaseTimers[0] > 0.0f;
    return held ? 0.0f : entity->frameTime;
}

// 0x82542E90
Entity* Entity_FindBoltHead(Entity* entity)
{
    const GameWorld* const world = entity->world;
    if (!entity->linkedElementId)
        return nullptr;
    const LevelElement* const element = LevelElements_FindById(world->elementLists, entity->linkedElementId);
    if (!element || element->type != kElementWithEntity)
        return nullptr;
    for (auto* entry = InlineArray_Begin<WorldObjectEntry>(world->objects);
         entry < InlineArray_End<WorldObjectEntry>(world->objects); ++entry)
    {
        auto* const other = reinterpret_cast<Entity*>(entry->object);
        if (other->elementId == entity->linkedElementId)
            return other;
    }
    return nullptr;
}

// 0x82542F10. The bolt head hears the message first, and the entity may still change its answer.
int32_t Entity_RegisterBoltHead(Entity* entity, int32_t canBeTurned, int32_t releasesAfterTurn, int32_t combination, float proximityRange, float waitTime,
                             int32_t isSilent)
{
    Entity* const boltHead = Entity_FindBoltHead(entity);
    if (!boltHead)
        return 0;
    WorldMessageBoltHeadRegister message{};
    WorldMessage_Init(&message, kObjMsgBanjoBoltHeadRegister);
    message.boltHeadId = 0;
    message.canBeTurned = canBeTurned;
    message.releasesAfterTurn = releasesAfterTurn;
    message.combination = combination;
    message.isSilent = isSilent;
    message.proximityRange = proximityRange;
    message.waitTime = waitTime;
    message.turnedEntity = entity;
    message.boltHead = boltHead;
    boltHead->objectClass->handleMessage(reinterpret_cast<Object*>(boltHead), &message);
    entity->objectClass->handleMessage(reinterpret_cast<Object*>(entity), &message);
    return message.isRegistered;
}

// 0x82542FC8
int32_t Entity_SetBoltHeadActive(Entity* entity, int32_t active)
{
    Entity* const boltHead = Entity_FindBoltHead(entity);
    if (!boltHead)
        return 0;
    WorldMessageBoltHeadActiveStatus message{};
    WorldMessage_Init(&message, kObjMsgBanjoBoltHeadSetActiveStatus);
    message.canBeTurned = active;
    boltHead->objectClass->handleMessage(reinterpret_cast<Object*>(boltHead), &message);
    return 1;
}

// 0x824A2270
int32_t WorldChallenges_FindActOfLevel(const AssetId* level, int32_t* index, uint8_t* kind)
{
    for (int32_t i = 0; i < 9; ++i)
    {
        const WorldChallenges* const challenges = g_worldChallenges[i];
        if (!challenges)
            continue;
        for (int32_t act = 0; act < challenges->actCount; ++act)
        {
            if (!Movie_SameAsset(&challenges->acts[act].challenges->levelAsset, level))
                continue;
            if (index)
                *index = i;
            if (kind)
                *kind = static_cast<uint8_t>(challenges->acts[act].actId);
            return 1;
        }
    }
    return 0;
}

// 0x82271610
int32_t CalloutEffects_HasRunning(Entity* entity, const CalloutEffects* effects)
{
    for (int32_t i = 0; i < effects->effectCount; ++i)
    {
        if (effects->effects[i].effect->isActive)
            return 1;
    }
    for (int32_t i = 0; i < effects->attachedFxCount; ++i)
    {
        for (auto* fx = InlineArray_Begin<AvatarAttachedFx>(entity->attachedEffects);
             fx < InlineArray_End<AvatarAttachedFx>(entity->attachedEffects); ++fx)
        {
            if (fx->id == effects->attachedFxIds[i])
                return 1;
        }
    }
    return 0;
}

// 0x823A7FB0
void CalloutEffects_PlaceAlong(Entity* entity, CalloutEffects* effects, const Vec4* position, const Vec4* direction)
{
    for (int32_t i = 0; i < effects->effectCount; ++i)
    {
        effects->effects[i].effect->placedPosition = *position;
        effects->effects[i].effect->placedAxis = *direction;
    }
    if (!effects->attachedFxCount)
        return;
    float pitch;
    float yaw;
    Vector3_ToPitchYaw(&pitch, &yaw, *direction);
    for (int32_t i = 0; i < effects->attachedFxCount; ++i)
    {
        ParticleEmitter* const emitter = avatar_FindAttachedFx(entity, effects->attachedFxIds[i]);
        if (!emitter)
            continue;
        emitter->position = *position;
        emitter->angles[0] = pitch;
        emitter->angles[1] = yaw;
        emitter->angles[2] = 0.0f;
    }
}

// 0x8223C9B0
void CalloutEffects_MoveTo(Entity* entity, CalloutEffects* effects, const Vec4* position)
{
    for (int32_t i = 0; i < effects->effectCount; ++i)
    {
        if (Effect* const effect = effects->effects[i].effect)
        {
            effect->placedPosition = *position;
            effect->position = *position;
        }
    }
    for (int32_t i = 0; i < effects->attachedFxCount; ++i)
    {
        if (ParticleEmitter* const emitter = avatar_FindAttachedFx(entity, effects->attachedFxIds[i]))
            emitter->position = *position;
    }
}

// 0x823A7DB0
void CalloutEffects_MoveToEntity(Entity* entity, CalloutEffects* effects)
{
    for (int32_t i = 0; i < effects->effectCount; ++i)
    {
        Effect* const effect = effects->effects[i].effect;
        if (!effect)
            continue;
        Vec4 position = entity->position;
        if (const ModelNode* const point = effects->effects[i].point)
            ModelNode_GetPosition(point, &entity->transform, nutty_acres::Bones(entity), &position);
        effect->placedPosition = position;
        effect->position = position;
    }
    for (int32_t i = 0; i < effects->attachedFxCount; ++i)
    {
        if (ParticleEmitter* const emitter = avatar_FindAttachedFx(entity, effects->attachedFxIds[i]))
            emitter->position = entity->position;
    }
}

// 0x822BA6C0
void Entity_GetSideAxis(const Entity* entity, Vec4* out)
{
    *out = Vec4_Scaled(entity->transform.r[0], 1.0f / (entity->modelScale * entity->scaleX));
}

// 0x82542750
bool Explosion_Step(Explosion* explosion)
{
    const float left = explosion->timeLeft;
    if (left == 0.0f)
        return true;
    const float radius = Math_Remap(left, 0.0f, explosion->duration, explosion->endRadius, explosion->startRadius);
    explosion->currentRadius = radius;
    const float strength = Math_Remap(left, 0.0f, explosion->duration, explosion->endStrength, explosion->startStrength);
    explosion->strengthShare = Math_Remap(strength, explosion->endStrength, explosion->startStrength, 0.0f, 1.0f);
    if (radius > 0.0f)
    {
        Explosion_HitWithinRadius(explosion, &explosion->position, radius, strength);
        Explosion_SplashWater(explosion);
    }
    bool over = false;
    if (explosion->timeLeft != 0.0f)
        over = !CountDown(explosion->timeLeft, explosion->owner->frameTime);
    explosion->isRunning = !over;
    return over;
}

// 0x82542A10. Each entity is told once, but one with collisionFlags's bit 1 has every later hit of its parts added too.
void Explosion_HitWithinRadius(Explosion* explosion, const Vec4* centre, float radius, float strength)
{
    Entity* const owner = explosion->owner;
    WorldQuery* const query = WorldQueries_ClaimQuery(owner->world->queries);
    *static_cast<Entity**>(InlineArray_Push(&query->ignored)) = owner;
    if (explosion->queryFlags)
        query->collisionLayers = explosion->queryFlags;
    const int32_t count = WorldQuery_SphereOverlap(query, centre, radius, 4, 0, 0);
    for (int32_t i = 0; i < count; ++i)
    {
        const WorldQueryResult& result = query->results[i];
        auto* const entity = static_cast<Entity*>(HavokEntity_UserData(result.body));
        const bool eachHit = (entity->collisionFlags & kTakesEachHit) != 0;
        const auto* const first = reinterpret_cast<const CastHit*>(result.hits->begin);
        const auto* const end = eachHit ? reinterpret_cast<const CastHit*>(result.hits->end) : first + 1;
        bool pushed = false;
        for (const CastHit* hit = first; hit < end; ++hit)
        {
            const Vec4 direction = Vec3_Normalize(Vec4_Sub(hit->position, *centre));
            const Vec4 impulse = owner->mass <= 0.0f ? Vec4{} : Vec4_Scaled(direction, strength);
            auto* const listed = InlineArray_End<IgnoredEntity>(explosion->reachedEntities);
            const bool known = std::any_of(InlineArray_Begin<IgnoredEntity>(explosion->reachedEntities), listed,
                                           [entity](const IgnoredEntity& entry) { return entry.entity == entity; });
            void* part = nullptr;
            if (known && eachHit)
            {
                Entity_RecordContact(entity, hit->body, hit->part, owner, nullptr, &hit->position, &hit->normal,
                                    hit->shapeKey, &impulse, kContactExplosion, explosion->contactFlags, &part,
                                    explosion->strengthShare);
            }
            if ((!pushed || part) && !explosion->reachOverride)
            {
                void* const body = part ? part : hit->body;
                if (body && (HavokEntity_FilterInfo(body) & kFilterLayer) != kLayerNotPushed)
                    RigidBody_PushAtPoint(body, &hit->position, &direction, strength, owner->frameTime);
                pushed = true;
            }
            if (!known && ReachEntity(explosion, entity, hit, impulse))
                IgnoredEntities_Add(&explosion->reachedEntities, owner->world, entity, 1);
        }
    }
    query->ignored.count = 0;
    query->ignored.end = query->ignored.data;
    query->world->objectGrid.slotsInUse[query->slot] = 0;
}

// 0x82542DE8
void Explosion_SplashWater(const Explosion* explosion)
{
    LevelWater* const water = explosion->owner->world->water;
    Vec4 bottom = explosion->position;
    bottom.y -= explosion->currentRadius;
    float height;
    if (water && LevelWater_GetHeight(water, &bottom.x, &height, nullptr, 0) && bottom.y < height)
        PhysicsObject_PlayWaterSplashAudio(explosion->owner, 1.0f, bottom);
}

// 0x82542860
bool RigidBody_PushAtPoint(void* body, const Vec4* point, const Vec4* direction, float scale, float time)
{
    const uint8_t motion = HavokEntity_MotionType(body);
    if (motion == kKeyframedMotion || motion == kFixedMotion)
        return false;
    const bool hard = HavokEntity_HasProperty(body, kPropertyMovingPart);
    Vec4 push = *direction;
    push.y *= hard ? 1.0f : 0.5f;
    const float force = Math_Remap(hkpRigidBody_getMass(HavokEntity_Motion(body)), 0.0f, 1000.0f, 350.0f,
                                   hard ? 10000.0f : 3000.0f);
    push = Vec4_Scaled(Vec3_Normalize(push), force * scale);
    hkpEntity_Activate(body);
    HavokEntity_ApplyForceAt(body, time, &push, point);
    return true;
}

// 0x82548C60. The Xbox looks both names up again every step unless the first one's row is 0.
void HeatState_Step(HeatState* state, GameWorld* world, const Vec4* position,
                                    Entity* entity)
{
    const float step = Entity_GetUnpausedFrameTime(entity);
    if (state->liquidDamageRow == -1 || state->breathDamageRow)
    {
        state->breathDamageRow = CollisionDamageTable_FindRow(&world->collisionEffects, "weldarsbreath");
        state->liquidDamageRow = CollisionDamageTable_FindRow(&world->collisionEffects, "liquidsquirter");
    }
    state->isChanging = 0;
    state->hasChangedOver = 0;

    // Water moves a hot thing on and a cold one back, and fire does the opposite.
    const float wet = state->isHot ? step : -step;
    if (!state->isHot && state->freezeTimeLeft > 0.0f && state->freezeChangeTime > 0.0f)
    {
        state->isChanging = 1;
        state->changeProgress -= step / state->freezeChangeTime;
    }
    if (state->isHot && state->freezeTimeLeft > 0.0f && state->freezeChangeTime > 0.0f)
    {
        state->isChanging = 1;
        state->changeProgress += step / state->freezeChangeTime;
    }
    else if (HeatState_IsInWater(state, world, position, entity) && state->waterChangeTime > 0.0f)
    {
        state->isChanging = 1;
        state->changeProgress += wet / state->waterChangeTime;
    }
    else if (state->touchesSwamp && state->waterChangeTime != 0.0f)
    {
        if (!state->isHot)
            state->isChanging = 1;
        state->changeProgress += wet / state->waterChangeTime;
    }
    else if (LiquidHit(state, entity) && state->liquidHitChangeTime > 0.0f)
    {
        state->isChanging = 1;
        state->changeProgress += wet / state->liquidHitChangeTime;
    }
    else if (FlameHit(state, entity) && state->breathChangeTime != 0.0f)
    {
        state->changeProgress -= wet / state->breathChangeTime;
    }
    else if (state->isInFlames && state->flamesChangeTime != 0.0f)
    {
        state->changeProgress -= wet / state->flamesChangeTime;
    }
    else
    {
        const float on = state->isHot ? state->burnOutTime : state->selfHeatTime;
        if (on > 0.0f)
            state->changeProgress += step / on;
        if (state->isHot ? state->recoverTime > 0.0f : state->recoverTime != 0.0f)
            state->changeProgress -= step / state->recoverTime;
    }

    if (state->freezeChangeTime > 0.0f)
        CountDown(state->freezeTimeLeft, step);
    if (state->changeProgress >= 1.0f)
    {
        state->breathHitTimeLeft = 0.0f;
        state->liquidHitTimeLeft = 0.0f;
        state->hasChangedOver = 1;
        state->isHot = !state->isHot;
        state->changeProgress = 0.0f;
    }
    else if (state->changeProgress < 0.0f)
    {
        state->changeProgress = 0.0f;
    }
    state->wasHitByLiquid = 0;
}

// 0x82549030
int32_t HeatState_IsInWater(const HeatState* state, GameWorld* world, const Vec4* position,
                                     const Entity* entity)
{
    const float bottom = position->y - state->probeRadius;
    float height;
    Vec4 down;
    Vec4 current;
    LevelWaterHit hit;
    if (World_GetWaterAt(world, position, &height, &down, &current, &hit) && !hit.waterKind &&
        height > state->depthShare * state->probeRadius * 2.0f + bottom)
    {
        return 1;
    }
    if (!entity || !entity->area)
        return 0;
    const InlineArray& groups = entity->world->enclosedAreaSurfaces;
    auto* const end = InlineArray_End<EnclosedAreaSurface>(groups);
    const auto* const group =
        std::find_if(InlineArray_Begin<EnclosedAreaSurface>(groups), end,
                     [entity](const EnclosedAreaSurface& each) { return each.surfaceKind == entity->area->surfaceKind; });
    return group < end && group->hasWater;
}
