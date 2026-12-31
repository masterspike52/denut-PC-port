#include "game/banjoactor_hit.h"

#include <cmath>

#include "core/caff.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "core/string_util.h"
#include "game/actor_body.h"
#include "game/actor_body_banjo.h"
#include "game/actor_body_points.h"
#include "game/actor_parts.h"
#include "game/avatar_callouts.h"
#include "game/avatar_projectiles.h"
#include "game/collision_info.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/entity_strategy.h"
#include "game/level_shapes.h"
#include "game/player_stats.h"
#include "game/script_conditions.h"
#include "game/state_common.h"
#include "game/state_hurt.h"
#include "game/state_misc.h"
#include "game/state_util.h"
#include "game/vehicle_block.h"
#include "game/vehicle_core.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"

namespace
{
constexpr uint8_t kHitThrows = 1; // ActorHit::attackKind
constexpr uint8_t kHitKnocksDown = 2;
constexpr uint8_t kHitStaggers = 4;
constexpr uint8_t kHitFreezes = 5;

constexpr int32_t kStateFrozen = 65; // actorBodyStateId_ indices
constexpr int32_t kStateThrown = 70;
constexpr int32_t kStateStaggered = 71;
constexpr int32_t kStateKeptFor = 32; // the player stat its dizziness lasts by
constexpr int32_t kCalloutHurt = 159;

constexpr float kPi = 3.1415927f;
constexpr float kQuarterPi = 0.7853982f; // flt_82DA32F4
constexpr float kRadiansPerDegree = 0.017453292f;

bool HasState(ActorBody* body, int32_t state)
{
    return body->states.states && actorBody_FindState(&body->states, state);
}

// The state for a hit, the two after it in water: the second in mode 3.
int32_t StateFor(const ActorBody* body, int32_t onLand, int32_t inWater)
{
    if (!actor_state::Flag(body, kActorBodyFlagIsWaterBased))
        return onLand;
    return body->bodyMode == 3 ? inWater + 1 : inWater;
}

// Keeps who hit it and how on the body.
void KeepHit(ActorBody* body, const ActorHit* hit, int32_t taken)
{
    body->damageTaken = taken;
    body->blamedEntity = hit->blamedEntity;
    body->attackingActor = hit->attacker;
    body->attacker = hit->hitter;
    body->hitKind = hit->attackKind;
    body->hasRecoveredFromHit = 0;
    body->hitPush = hit->impulse;
}

// The body its wrench holds.
const void* HeldBody(const ActorBody* body)
{
    const ActorWrenchCarry* const held = body->capsule ? body->capsule->carry : nullptr;
    return held && held->spring && !held->letsGo ? held->heldBody : nullptr;
}

// Whether its own hit points have hit that already.
bool HasHit(const ActorBody* body, const void* other)
{
    if (!body->attackPoints)
        return false;
    const auto* const end = InlineArray_End<ActorAttackPointHit>(body->attackPoints->hits);
    for (const auto* hit = InlineArray_Begin<ActorAttackPointHit>(body->attackPoints->hits); hit < end; ++hit)
    {
        if (hit->entity == other)
            return true;
    }
    return false;
}

void TellListeners(const GameWorld* world, void* message)
{
    for (const WorldActorEntry* entry = world->actors; entry < world->actorsEnd; ++entry)
        entry->actor->HandleMessage(message);
}
} // namespace

// 0x823CD070. A second look at invulnerableCounts for hits with bit 0 of unk74, telling of message 114, can't be
// reached.
void banjoactorBody_TakeHit(ActorBody* body, ActorHit* hit, ActorHitResult* out)
{
    constexpr float kRecent = 0.8f;
    constexpr uint8_t kPlayers = 2; // Entity::entityKind
    Entity* const entity = body->entity;
    out->damage = 0.0f;
    out->tookEffect = 0;
    out->isKnockDown = 0;
    if (actor_state::Flag(body, kActorBodyFlagSupressAttackReactions))
        return;
    for (const uint8_t held : body->invulnerableCounts)
    {
        if (held)
            return;
    }
    if ((entity->entityKind == kPlayers || Entity_IsLocalHumanPlayer(entity)) && !Entity_IsGroupReleased(entity) && !hit->alwaysHits)
        return;
    if (entity->removalLink.prev)
        return;

    hit->attackKind = static_cast<uint8_t>(banjoactorBody_FindAttackReaction(body, hit));
    ++body->recentHitCount;
    body->recentHitTime = kRecent;
    banjoactorBody_AdjustHitKind(body, hit);
    switch (hit->attackKind)
    {
    case kHitThrows:
        banjoactorBody_ThrowByHit(body, hit, out);
        break;
    case kHitKnocksDown:
        banjoactorBody_KnockDownByHit(body, hit, out);
        break;
    case kHitStaggers:
        banjoactorBody_StaggerByHit(body, hit, out);
        break;
    case kHitFreezes:
        banjoactorBody_FreezeByHit(body, hit, out);
        break;
    default:
        break;
    }
    if (!out->tookEffect)
        return;

    WorldMessageActorHit message{};
    const int32_t listenersOnly = hit->tellsListenersOnly;
    WorldMessage_Init(&message, kObjMsgSceneActorHit);
    message.actor = entity;
    message.attacker = hit->attacker;
    message.damage = static_cast<int32_t>(out->damage);
    message.isKnockDown = out->isKnockDown;
    message.tellsAttacker = hit->tellsAttacker;
    TellListeners(entity->world, &message);
    if (!listenersOnly)
        ScriptEvents_Add(&entity->world->scriptEvents, &message, nullptr, 0.0f, 0.0f);
}

// 0x823CD328
void banjoactorBody_ShowHit(ActorBody* body, const ActorHit* hit, const ActorHitResult* out)
{
    constexpr float kOff = 0.25f; // flt_82108AAC
    constexpr int32_t kSphere = 1; // CastHit::shapeKind
    constexpr int32_t kPlane = 5;
    Vec4 point = hit->position;
    if (hit->hits)
    {
        const auto* const first = reinterpret_cast<const CastHit*>(hit->hits->begin);
        const Vec4& centre = first->shapePoints[0];
        if (first->shapeKind == kSphere)
            point = actor_state::Add(centre, actor_state::Times(Vec3_Normalize(actor_state::Minus(point, centre)),
                                                                first->shapePoints[1].x + kOff));
        else if (first->shapeKind == kPlane)
            point = actor_state::Add(centre, actor_state::Times(Vec3_Normalize(first->shapePoints[1]), kOff));
    }
    if (hit->attacker)
        banjoactorBody_RunHitCallouts(body, hit->attacker, &point, static_cast<uint32_t>(out->isKnockDown), out->damage == 0.0f);
}

// 0x82230428
void banjoactorBody_CheckContactHits(ActorBody* body)
{
    constexpr float kSteepest = 0.3f;
    constexpr float kHardEnough = 15.0f;
    constexpr float kHardest = 30.0f;
    constexpr uint32_t kSkipped = 0x10005; // CollisionContactRecord::flags
    constexpr uint32_t kRecordFromForce = 2;
    constexpr uint32_t kThrows = 0x10; // CollisionContact::flags
    constexpr uint32_t kTwice = 0x80;
    constexpr uint32_t kFreezes = 0x200;
    constexpr uint32_t kKnocksDown = 0x200000;

    const Entity* const entity = body->entity;
    if (body->contactHitDelay != 0.0f)
        body->contactHitDelay = actor_state::CountDown(body->contactHitDelay, entity->frameTime);
    if (body->ignoresContactHits)
        return;

    CollisionContact* best = nullptr;
    auto* contact = InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts);
    const auto* const last = InlineArray_End<CollisionContactRecord>(entity->collisionInfo.records);
    for (const auto* record = InlineArray_Begin<CollisionContactRecord>(entity->collisionInfo.records); record < last;
         ++record, ++contact)
    {
        if ((record->flags & kSkipped) || (body->physicsKind == 1 && (record->flags & kRecordFromForce)))
            continue;
        if (contact->otherBody && (contact->otherBody == HeldBody(body) || HasHit(body, contact->otherBody)))
            continue;
        const auto* const other = static_cast<const Entity*>(contact->otherEntity);
        if (!(contact->flags & kThrows))
        {
            if (contact->normal.y >= kSteepest ||
                -actor_state::Dot(contact->normal, entity->velocity) >= actor_state::Dot(contact->normal, other->velocity))
                continue;
        }
        if (body->rideVehicle && body->rideVehicle == other)
            continue;
        if (entity->containerVehicle && entity->containerVehicle == other)
        {
            const CastHit& ground = body->contacts[0];
            if (body->physicsKind || (ground.isHit ? ground.entity : nullptr) == entity->containerVehicle)
                continue;
        }
        if (contact->flags & kFreezes)
        {
            if (!HasState(body, kStateFrozen))
                continue;
            best = contact;
            break;
        }
        if (contact->flags & kTwice)
            contact->impulse *= 2.0f;
        if (!best || contact->impulse > best->impulse)
            best = contact;
    }
    if (!best)
        return;

    int32_t kind = 0;
    if (best->impulse >= kHardest || (best->flags & kKnocksDown))
        kind = kHitKnocksDown;
    else if (best->impulse >= kHardEnough || (best->flags & kThrows))
        kind = kHitThrows;
    if (best->flags & kFreezes)
        kind = kHitFreezes;
    if (!kind)
        kind = (best->flags & kTwice) ? kHitThrows : 0;
    if (actor_state::Flag(body, kActorBodyFlagIsFrozen))
        kind = 0;
    if (kind)
        banjoactorBody_TakeContactHit(body, best, kind);
}

// 0x823CCF40
void banjoactorBody_TakeContactHit(ActorBody* body, const CollisionContact* contact, int32_t kind)
{
    constexpr float kHold = 0.5f;
    constexpr uint32_t kThrows = 0x10;
    if (body->contactHitDelay > 0.0f && kind <= body->lastContactHitKind && !(contact->flags & kThrows))
        return;
    ActorHit hit{};
    hit.position = contact->point;
    hit.normal = contact->normal;
    hit.impulse = actor_state::Times(contact->normal, contact->impulse);
    hit.direction = contact->normal;
    hit.hitter = static_cast<Entity*>(contact->otherEntity);
    hit.tellsAttacker = 1;
    hit.damageRow = contact->damageRow;
    hit.damageScale = contact->damageScale;
    hit.surface = contact->otherSurface;
    hit.attackKind = static_cast<uint8_t>(kind);
    hit.unk74 = kind == kHitKnocksDown ? 2 : 1;
    hit.isThrowContact = (contact->flags & kThrows) ? 1 : 0;
    ActorHitResult out;
    banjoactorBody_TakeHit(body, &hit, &out);
    banjoactorBody_ShowHit(body, &hit, &out);
    body->lastContactHitKind = kind;
    body->contactHitDelay = kHold;
}

// 0x823CD630
int32_t banjoactorBody_FindAttackReaction(ActorBody* body, const ActorHit* hit)
{
    Entity* const entity = body->entity;
    AttackReactionMessage ask{};
    WorldMessage_Init(&ask, kMsgActorFindAttackReaction);
    ask.asker = entity;
    ask.source = hit;
    if (Entity* const attacker = hit->attacker ? hit->attacker : hit->hitter)
    {
        actor_state::Send(attacker, &ask);
        if (ask.isAnswered)
            return ask.reaction;
    }
    actor_state::Send(entity, &ask);
    return ask.isAnswered ? ask.reaction : hit->attackKind;
}

// 0x823CD540
void banjoactorBody_AdjustHitKind(ActorBody* body, ActorHit* hit)
{
    constexpr float kLight = 8.0f; // flt_820FED64
    const bool gently =
        body->bodyMode == 4 || (!body->physicsKind && hit->isThrowContact && banjoactorBody_GetHitDamage(body, hit) <= kLight);
    if (gently && hit->attackKind == kHitKnocksDown)
        hit->attackKind = kHitThrows;
    if (body->physicsKind != 1)
        return;
    if (hit->attackKind == kHitThrows && !HasState(body, kStateThrown))
        hit->attackKind = kHitKnocksDown;
    body->mover->impactCalloutChance = 1.0f;
}

// 0x823CDEE8
float banjoactorBody_GetHitDamage(const ActorBody* body, const ActorHit* hit)
{
    const float speed = std::sqrt(actor_state::Dot(hit->impulse, hit->impulse));
    if (hit->damageRow == -1 || body->damageColumn == -1)
        return 0.0f;
    return CollisionDamageTable_GetDamage(&body->entity->world->collisionEffects, hit->damageRow, body->damageColumn, speed, hit->damageScale);
}

// 0x823CDA60
void banjoactorBody_ThrowByHit(ActorBody* body, const ActorHit* hit, ActorHitResult* out)
{
    constexpr float kSpeed = 10.0f;
    Entity* const entity = body->entity;
    const auto taken = static_cast<int32_t>(actorBody_TakeDamage(body, banjoactorBody_GetHitDamage(body, hit)));
    if (actor_state::Flag(body, kActorBodyFlagIsInKnockDown))
        return;
    const int32_t state = StateFor(body, kStateThrown, 72);
    if (HasState(body, state))
    {
        const float speed = (body->hitReactions ? body->hitReactions->throwScale : 1.0f) * kSpeed;
        if (speed != 0.0f)
        {
            float yaw;
            Vector3_ToYaw(&yaw, hit->direction);
            const Vec4 velocity = Vector3_MoveAlongYaw(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, yaw, speed);
            Actor_SetVelocity(body, &velocity, false);
        }
        banjoactorBody_TurnToAttacker(body, hit->attacker ? hit->attacker : hit->hitter);
        KeepHit(body, hit, taken);
        body->knockDownsInARow = 0;
        const float angle = Entity_GetHitAngle(entity, &hit->impulse);
        banjoactorBody_EnterHurtState(body, state, angle, hit->hitBone);
        out->tookEffect = 1;
    }
    out->damage = static_cast<float>(taken);
    Entity_RunBodyImpactCallout(entity, hit->surface, &hit->position, &hit->normal);
}

// 0x823CDCE0
void banjoactorBody_KnockDownByHit(ActorBody* body, const ActorHit* hit, ActorHitResult* out)
{
    const int32_t state = reinterpret_cast<const ActorBodyClass*>(body->objectClass)->getKnockDownState(body);
    const bool falls = HasState(body, state);
    if (!falls && HasState(body, kStateThrown))
    {
        banjoactorBody_ThrowByHit(body, hit, out);
        return;
    }
    body->unk360 = 0;
    const auto taken = static_cast<int32_t>(actorBody_TakeDamage(body, banjoactorBody_GetHitDamage(body, hit)));
    if (falls)
        banjoactorBody_FallFromHit(body, hit, out, taken);
    Entity_RunBodyImpactCallout(body->entity, hit->surface, &hit->position, &hit->normal);
}

// 0x823CDDC8
void banjoactorBody_FallFromHit(ActorBody* body, const ActorHit* hit, ActorHitResult* out,
                                     int32_t taken)
{
    KeepHit(body, hit, taken);
    if (hit->countsKnockDown)
        ++body->knockDownsInARow;
    else
        body->knockDownsInARow = 0;
    body->dizzyTime = Entity_GetStat(body->entity, kStateKeptFor);
    actorBody_LetGoOfCarried(body, 0);
    banjoactorBody_StartKnockDown(body, &hit->impulse, actor_state::Random() * 0.20000005f + 0.9f);
    out->isKnockDown = 1;
    out->damage = static_cast<float>(taken);
    out->tookEffect = 1;
}

// 0x823CD8C0
void banjoactorBody_StaggerByHit(ActorBody* body, const ActorHit* hit, ActorHitResult* out)
{
    if (actor_state::Flag(body, kActorBodyFlagIsInKnockDown))
        return;
    const auto taken = static_cast<int32_t>(actorBody_TakeDamage(body, banjoactorBody_GetHitDamage(body, hit)));
    KeepHit(body, hit, taken);
    body->knockDownsInARow = 0;
    banjoactorBody_EnterStaggeredState(body, Entity_GetHitAngle(body->entity, &hit->impulse), hit->hitBone);
    out->tookEffect = 1;
    out->damage = static_cast<float>(taken);
}

// 0x823CD980
void banjoactorBody_EnterStaggeredState(ActorBody* body, float angle, int16_t bone)
{
    body->dizzyTime = Entity_GetStat(body->entity, kStateKeptFor);
    actorBody_LetGoOfCarried(body, 0);
    const int32_t state = body->health == 0.0f && body->maxHealth != 0.0f ? body->mover->deathState : kStateStaggered;
    if (!HasState(body, state) || !state || !actorBody_ChangeState(body, state) || !body->hitReactions)
        return;
    if (const EntityAnimEntry* const animation = banjoactorBody_FindHitAnimation(body, angle, bone, body->hitReactions))
        Entity_PlayAnimEntry(body->entity, animation);
}

// 0x823CD6F8
void banjoactorBody_FreezeByHit(ActorBody* body, const ActorHit* hit, ActorHitResult* out)
{
    if (actor_state::Flag(body, kActorBodyFlagIsInKnockDown))
        return;
    const auto taken = static_cast<int32_t>(actorBody_TakeDamage(body, banjoactorBody_GetHitDamage(body, hit)));
    const int32_t state = StateFor(body, kStateFrozen, 66);
    if (!HasState(body, state))
        return;
    KeepHit(body, hit, taken);
    body->knockDownsInARow = 0;
    banjoactorBody_EnterFrozenState(body, state);
    out->tookEffect = 1;
    out->damage = static_cast<float>(taken);
}

// 0x823CD7F8
void banjoactorBody_EnterFrozenState(ActorBody* body, int32_t state)
{
    constexpr float kFrozenFor = 6.0f; // flt_82108A18
    constexpr int32_t kThawing = 3;    // ActorBody::freezePhase
    body->frozenTimeLeft += kFrozenFor;
    if (!body->freezePhase || body->freezePhase == kThawing)
        actorBody_SetFreezePhase(body, 1);
    actor_state::SetFlag(body, kActorBodyFlagIsFrozen);
    body->dizzyTime = 0.0f;
    actorBody_LetGoOfCarried(body, 0);
    if (!state || !actorBody_ChangeState(body, state))
        actor_state::ClearFlag(body, kActorBodyFlagIsFrozen);
}

// 0x8227B7F8
int32_t banjoactorBody_StartKnockDown(ActorBody* body, const Vec4* velocity, float scale)
{
    constexpr uint8_t kGruntbot = 5; // Entity::entityKind
    Entity* const entity = body->entity;
    if (body->health == 0.0f && body->maxHealth != 0.0f && body->hitReactions && body->hitReactions->deathWallAction &&
        actor_state::Random() <= body->hitReactions->deathWallChance)
    {
        actorBody_SendDying(body);
        if (body->hitReactions && (body->hitReactions->deathWallAction == 1 || body->hitReactions->deathWallAction == 2))
        {
            Entity_SendDied(entity);
            if (!Entity_IsLocalHumanPlayer(entity))
                Entity_RemoveWithChildren(entity, 0);
        }
        return 1;
    }
    if (entity->entityKind == kGruntbot)
        Entity_RunCallouts(entity, kCalloutHurt, nullptr);
    const int32_t state = reinterpret_cast<const ActorBodyClass*>(body->objectClass)->getKnockDownState(body);
    if (!HasState(body, state) || !actor_state::IsLocal(entity))
        return 0;
    ++body->knockDownCount;
    ++body->knockDownsInARow;
    body->lieTime = scale;
    body->knockDownVelocity = *velocity;
    if (state)
        actorBody_ChangeState(body, state);
    return 1;
}

// 0x8227AF38
void banjoactorBody_RunHitCallouts(ActorBody* body, const Entity* other, const Vec4* point, uint32_t down, int32_t unhurt)
{
    constexpr uint32_t kUsers = 1; // WorldPad::flags
    Entity* const entity = body->entity;
    const GameWorld* const world = entity->world;
    const int32_t kind = down ? 1 : 0;
    if ((entity->pad->flags & kUsers) && world->padListCount && unhurt)
    {
        for (const WorldPad* pad = World_CurrentPadList(world)->pad; pad; pad = pad->next)
        {
            if (pad == entity->pad)
            {
                Entity_RunCalloutsAt(entity, kind + 4, point);
                return;
            }
        }
    }
    const bool byAnother = other ? entity->entityKind == 1 && other->entityKind != 1 : entity->entityKind == 1;
    const float scale = body->hitReactions ? body->hitReactions->particleScale : 1.0f;
    Entity_RunCalloutsScaled(entity, kind + (byAnother ? 6 : 2), point, scale);
}

// 0x823A56C0
void Entity_RunCalloutsScaled(Entity* entity, int32_t id, const Vec4* position, float scale)
{
    constexpr uint32_t kPositionAndScale = 0x41; // ParticleSpawnParams::flags
    static ParticleSpawnParams params{}; // g_attachedFxSpawnParams
    Vector3_Store(params.position, *position);
    params.scale = scale;
    params.flags = kPositionAndScale;
    Entity_RunCallouts(entity, id, &params);
}

// 0x8227B5F0
float Entity_GetHitAngle(Entity* entity, const Vec4* way)
{
    constexpr float kLeast = 0.052359879f; // 3 degrees
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    float yaw;
    Vector3_ToYaw(&yaw, *way);
    const float angle = actor_state::WrapAngle(actor_state::WrapAngle(yaw + kPi) - angles[1]);
    if (std::fabs(angle) < kLeast || std::fabs(angle) >= kQuarterPi)
        return angle;
    return angle > 0.0f ? kQuarterPi : -kQuarterPi;
}

// 0x8227B6C8
void banjoactorBody_TurnToAttacker(ActorBody* body, const Entity* other)
{
    Entity* const entity = body->entity;
    if (body->hitReactions && !body->hitReactions->turnsToAttacker)
        return;
    Vec4 to = other->position;
    const Vec4 before = actor_state::Minus(to, other->velocity);
    const Vec4 now = Vec3_Normalize(actor_state::Minus(to, entity->position));
    if (actor_state::Dot(now, Vec3_Normalize(actor_state::Minus(before, entity->position))) <= 0.0f)
        to = before;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    Vector3_ToYaw(&angles[1], actor_state::Minus(to, entity->position));
    Entity_SetAngles(entity, angles, 0);
}

// 0x8227BA68
const EntityAnimEntry* banjoactorBody_FindHitAnimation(ActorBody* body, float angle, int16_t bone, const ActorHitReactions* settings)
{
    static constexpr const char* kParts[19] = {"head",     "torso",   "leftarm",  "rightarm", "leftleg",
                                               "rightleg", "leftleg", "rightleg", "leftarm",  "rightarm",
                                               "leftarm",  "leftarm", "rightarm", "rightarm", "leftleg",
                                               "leftleg",  "rightleg", "rightleg", "torso"};
    const auto* const entries = reinterpret_cast<const ActorHitAnimation*>(Caff_Pointer(settings->hitAnimations));
    AngleSearch search{actor_state::WrapAngle(angle), 0, 0, 0.0f};
    for (int32_t i = 0; i < settings->hitAnimationCount; ++i)
        AngleSearch_ConsiderCandidate(&search, entries[i].angle * kRadiansPerDegree);
    const char* const name = reinterpret_cast<const char*>(Caff_Pointer(entries[search.bestIndex].animationName));
    char full[0x800];
    String_Printf(full, sizeof(full), "%s_%s", name, bone >= 0 && bone < 19 ? kParts[bone] : "");
    const EntityAnimEntry* const animation = actor_state::FindAnimation(body, full);
    return animation ? animation : actor_state::FindAnimation(body, name);
}
