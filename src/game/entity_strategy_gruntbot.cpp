#include "game/entity_strategy_gruntbot.h"

#include <algorithm>
#include <cmath>

#include "core/inline_array.h"
#include "core/math.h"
#include "game/actor_body_banjo.h"
#include "game/avatar_buggy.h"
#include "game/avatar_callouts.h"
#include "game/avatar_effects.h"
#include "game/avatar_projectile.h"
#include "game/avatar_projectiles.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/entity_mind_drive.h"
#include "game/entity_states.h"
#include "game/game_callback3.h"
#include "game/info_point_display.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/object_grid.h"
#include "game/rope_ends.h"
#include "game/scene_control_common.h"
#include "game/script_commands.h"
#include "game/state_attack.h"
#include "game/state_misc.h"
#include "game/vehicle_messages.h"
#include "game/world_query.h"

using namespace entity_strategy;
using namespace gruntbot;
using actor_state::ClearFlag;
using actor_state::Flag;
using actor_state::Random;
using actor_state::SetFlag;

namespace
{
constexpr int32_t kContactCapacity = 16;
constexpr int32_t kLookBelowEvery = 30; // steps between two looks at what is below
constexpr int32_t kBodyStateCheer = 16; // the body state Celebrate needs
constexpr float kPlayerNear = 300.0f;
constexpr float kLookPeriod = 1.0f / 6.0f;
constexpr float kBadgeDistanceSq = 2025.0f; // flt_82D9EF48
constexpr float kNotDrivenHealth = 1.0f;    // a buggy's buggyHealth that needs no badge
constexpr float kTwoPi = 6.2831855f;
constexpr uint8_t kMotionTypeFixed = 7;
constexpr uint8_t kMotionTypeKeyframed = 6;
constexpr uint32_t kPropertyActorBody = 8209;       // 0x2011, of the bodies that take a velocity message
constexpr uint32_t kSearchVehicleTargets = 0x10000; // in Entity_AC0::searchFlags, only actors in vehicles
constexpr uint32_t kSearchOutsideShapes = 0x8000;
constexpr uint32_t kDrawFlag400000 = 0x400000;
constexpr uint32_t kContactFromBoot = 0x100000; // in CollisionContactRecord::flags
constexpr uint32_t kContactsSkipped = 0x12;
constexpr uint8_t kAttackKindOwn = 5; // AttackReactionSource::attackKind

// EntityAC8_704::deathState, the callout its body plays as it moves.
constexpr int32_t kMoveCallout = 63;
constexpr int32_t kFlyCallout = 64;

constexpr int32_t kCalloutEffectsStart = 68;
constexpr int32_t kCalloutEffectsEnd = 69;
constexpr int32_t kCalloutGone = 77;
constexpr int32_t kCalloutCarried = 159;
constexpr int32_t kCalloutHeld = 230;
constexpr int32_t kCalloutDying = 235;
constexpr int32_t kCalloutHovers = 245;
constexpr int32_t kCalloutSwims = 246;

// The stages of GruntbotStrategy::endStage.
enum DeathStage : int32_t
{
    kDeathSlow = 0,
    kDeathQuickens = 1,
    kDeathFast = 2,
};

struct DeathRoutineMessage : WorldMessage // objMsgId_Banjo_Actor_Gruntbot_ActivateDeathRoutine
{
    float duration; // 0x04, how long until it's over
};
struct ChallengeSetupMessage : WorldMessage // objMsgId_Banjo_Actor_Gruntbot_ChallengeSetup
{
    uint32_t challengeBits; // 0x04, the gameRef of those it's for
    uint32_t targetLimit;   // 0x08, their maxTargetPursuers, 0 to leave it
};

// The target its mind follows, or null.
TargetBox* Target(const Entity* entity)
{
    return entity->mind ? entity->mind->target : nullptr;
}

// Whether it's in water: its body's own say, its flag or its probe.
bool InWater(const Entity* entity)
{
    const EntityAC8* const body = entity->body;
    return body->medium == 1 || Flag(body, kActorBodyFlagIsAtWaterTop) || entity->isProbeInWater;
}

// Whether something that can't be pushed is right below it.
bool SolidBelow(const GruntbotStrategy* self)
{
    Entity* const entity = self->entity;
    const Vec4 from = entity->position;
    Vec4 to = {from.x, from.y - self->lookBelowDistance - entity->modelScale * entity->sphereRadius * entity->scaleZ, from.z, 0.0f};
    projectile::Query query(entity->world);
    query.Ignore(entity);
    if (entity->body->rideVehicle)
        query.Ignore(entity->body->rideVehicle);
    if (!entityStrategyGruntbot_util(query.entry, &from, &to))
        return false;
    for (int32_t i = 0; i < query.entry->resultCount; ++i)
    {
        const auto* const hit = static_cast<const Entity*>(HavokEntity_UserData(query.entry->results[i].body));
        if (!hit || !hit->rigidBody)
            continue;
        const uint8_t type = HavokEntity_MotionType(hit->rigidBody);
        if (type == kMotionTypeFixed || type == kMotionTypeKeyframed)
            return true;
    }
    return false;
}

// Whether an attack is to end in its retreat: it has one, and its target is close.
bool Retreats(const GruntbotStrategy* self, const Entity_AC4* mind, const Entity* entity)
{
    return Common_util_821B2CA8(mind, "retreat") && Target(entity) &&
           DistanceSq(entity->position, Target(entity)->shape.base) < self->retreatRangeSq;
}

void RemoveContacts(GruntbotStrategy* self, const void* entity, const void* body)
{
    for (auto* it = InlineArray_Begin<GruntbotContact>(self->contacts);
         it < InlineArray_End<GruntbotContact>(self->contacts);)
    {
        if ((entity && it->entity == entity) || (body && it->rigidBody == body))
            InlineArray_Remove(&self->contacts, it);
        else
            ++it;
    }
}

void ClearContacts(GruntbotStrategy* self)
{
    self->contacts.count = 0;
    self->contacts.end = self->contacts.data;
}

// The strategy its state goes on to, or kActorStrategyNull to stay.
int32_t NextState(GruntbotStrategy* self, Entity_AC4* mind, EntityAC8* body, Entity* entity)
{
    const float step = entity->frameTime;
    switch (self->currentStrategy)
    {
    case kActorStrategyAlert:
        if (HasGoals(mind))
            return kActorStrategyNull;
        if (!Target(entity) || self->alertStrategy == kActorStrategyNull)
            return kActorStrategyWait;
        if (self->alertStrategy != kActorStrategyApproach)
            return self->alertStrategy;
        switch (self->phase)
        {
        case kGruntbotPhaseWalk:
            return kActorStrategyApproach;
        case kGruntbotPhaseWater:
            return kActorStrategyApproachSwim;
        case kGruntbotPhaseAir:
            return kActorStrategyApproachFly;
        default:
            return kActorStrategyNull;
        }
    case kActorStrategyApproach:
        if (Flag(body, kActorBodyFlagIsOnTheFloor))
            self->takeOffDelayLeft = self->takeOffDelay;
        [[fallthrough]];
    case kActorStrategyApproachFly:
    case kActorStrategyApproachSwim:
        entityStrategyGruntbot_Slot5_helper_82482110(self);
        return kActorStrategyNull;
    case kActorStrategyAttack:
        if (!entityStrategyGruntbot_Slot5_helper_82482590(self))
            return kActorStrategyNull;
        ++self->attackCount;
        Common_util_8227E078(entity->mind, nullptr);
        if (entityStrategyGruntbot_Slot5_helper_824815D0(self))
            return kActorStrategyAttack;
        if (self->attackTimedOut && body->states.count && Common_util_821C5540(&body->states, kBodyStateCheer))
            return kActorStrategyCelebrate;
        if (Retreats(self, mind, entity))
        {
            DropTarget(entity->mind);
            return kActorStrategyRetreat;
        }
        return kActorStrategyFar;
    case kActorStrategyAttackAttachToVehicle:
        if (!Flag(body, kActorBodyFlagIsAttackingAttachAvatar) && !HasGoals(mind))
            return kActorStrategyFar;
        return Flag(body, kActorBodyFlagIsAttachedToAttachAvatar) ? kActorStrategyAttackAttachedToVehicle
                                                                  : kActorStrategyNull;
    case kActorStrategyAttackAttachedToVehicle:
        return Flag(body, kActorBodyFlagIsAttachedToAttachAvatar) ? kActorStrategyNull
                                                                  : kActorStrategyDetachedFromVehicle;
    case kActorStrategyAttackFromVehicle:
        if (!entityStrategyGruntbot_Slot5_helper_82482590(self))
            return kActorStrategyNull;
        ++self->attackCount;
        if (entityStrategyGruntbot_Slot5_helper_824815D0(self))
            return kActorStrategyAttackFromVehicle;
        DropTarget(entity->mind);
        Common_util_8227E078(entity->mind, nullptr);
        return kActorStrategyDriveBuggy;
    case kActorStrategyCarried:
        if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyCarried);
        return self->holderCount || self->knockOutTimeLeft > 0.0f ? kActorStrategyNull : kActorStrategyFar;
    case kActorStrategyCelebrate:
        if (HasGoals(mind))
            return kActorStrategyNull;
        return Retreats(self, mind, entity) ? kActorStrategyRetreat : kActorStrategyFar;
    case kActorStrategyDriveBuggy:
    case kActorStrategyDriveBuggyRoundCourse:
        EndEffects(self);
        return kActorStrategyNull;
    case kActorStrategyEvade:
        if (HasGoals(mind) || Flag(body, kActorBodyFlagIsInKnockDown))
            return kActorStrategyNull;
        return Target(entity) ? kActorStrategyEvade : kActorStrategyFar;
    case kActorStrategyKnockedDown:
        if (HasGoals(mind) || IsKnocked(body) || Flag(body, kActorBodyFlagIsInContainer) ||
            !Common_util_822012A8(entity))
            return kActorStrategyNull;
        if (self->holderCount > 0 || self->knockOutTimeLeft > 0.0f)
            return kActorStrategyCarried;
        if (Flag(body, kActorBodyFlagIsDizzy) ||
            (!Flag(body, kActorBodyFlagIsOnTheFloor) && self->phase == kGruntbotPhaseWalk))
            return kActorStrategyNull;
        return kActorStrategyFar;
    case kActorStrategyRetreat:
        return HasGoals(mind) ? kActorStrategyNull : kActorStrategyFar;
    case kActorStrategyReturnToSetupPosition:
        entityStrategyGruntbot_Slot5_helper_82481410(self);
        if (!Target(entity) || self->isWarpingBack)
            return kActorStrategyNull;
        self->alertDelayLeft -= step;
        return self->alertDelayLeft < 0.0f ? kActorStrategyAlert : kActorStrategyNull;
    case kActorStrategyWait:
        entityStrategyGruntbot_Slot5_helper_82481410(self);
        if (!Target(entity) && HasGoals(mind))
            return kActorStrategyNull;
        Common_util_8227E078(mind, nullptr);
        return kActorStrategyFar;
    case kActorStrategyFar:
        break;
    default:
        return kActorStrategyNull;
    }

    entityStrategyGruntbot_Slot5_helper_82481410(self);
    if (Target(entity))
    {
        self->alertDelayLeft -= step;
        if (self->alertDelayLeft < 0.0f)
            return kActorStrategyAlert;
    }
    const bool settled = self->phase == kGruntbotPhaseWalk
                             ? Flag(body, kActorBodyFlagIsOnTheFloor) && Flag(body, kActorBodyFlagIsStanding)
                             : Flag(body, kActorBodyFlagIsHovering) || Flag(body, kActorBodyFlagIsStanding);
    if (settled)
    {
        if (entity->targetShape && !LevelShape_ContainsPoint(&entity->position, entity->targetShape))
            return kActorStrategyReturnToSetupPosition;
        const Vec4 placed = {entity->placedPosition[0], entity->placedPosition[1], entity->placedPosition[2], 0.0f};
        if (self->maxDistanceSq != 0.0f && DistanceSq(placed, entity->position) > self->maxDistanceSq)
            return kActorStrategyReturnToSetupPosition;
    }
    if (!Common_util_821F4728(self, kPlayerNear) || HasGoals(mind) || !entity->isPlayerNear)
        return kActorStrategyNull;
    if ((self->phase == kGruntbotPhaseAir || self->phase == kGruntbotPhaseWater) && mind->lastGoalResult == kActorGoalFailed)
        return kActorStrategyReturnToSetupPosition;
    return kActorStrategyWait;
}
} // namespace

namespace gruntbot
{
void EndEffects(GruntbotStrategy* self)
{
    Entity* const entity = self->entity;
    if (!Common_util_82271610(entity, &self->phaseEffects))
        return;
    Common_util_821B6020(entity, &self->phaseEffects);
    Common_util_82223698(entity, kCalloutEffectsEnd, nullptr);
}

bool IsKnocked(const EntityAC8* body)
{
    return Flag(body, kActorBodyFlagIsBeingHit) || Flag(body, kActorBodyFlagIsInKnockDown) ||
           Flag(body, kActorBodyFlagUnderSuckUpControl) || Flag(body, kActorBodyFlagIsFrozen);
}

bool OnFoot(const TargetBox* box)
{
    return !box->kind && !Flag(box->entity->body, kActorBodyFlagIsInVehicle);
}

bool IsDown(const TargetBox* box)
{
    return !box->kind && (Flag(box->entity->body, kActorBodyFlagIsInKnockDown) ||
                           Flag(box->entity->body, kActorBodyFlagIsDizzy));
}

void ReleaseHold(Entity* entity)
{
    entity->hasNewTarget = 0;
    entity->stopsActuator = 1;
    entity->holdsTarget = 0;
}

int32_t StrategyByName(const char* name)
{
    return WorldChallenges_FindSortedName(kActorStrategyNames, kActorStrategyActionNames, name) + kActorStrategyActionEnabledDelay;
}

void TakeOut(Entity* entity)
{
    Common_util_82223698(entity, kCalloutGone, nullptr);
    Common_util_82384340(entity, 0);
}
} // namespace gruntbot

// 0x8247F7B0
void entityStrategyGruntbot_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(GruntbotStrategy);
    sizes->paramsSize = sizeof(GruntbotStrategyParams);
}

// 0x8247F7C8
const ObjectClass* EntityStrategyGruntbot_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyGruntbot_GetSize, entityStrategyGruntbot_Init, entityStrategyGruntbot_Destroy,
         entityStrategyGruntbot_HandleMessage, nullptr},
        entityStrategyGruntbot_Slot5,
        entityStrategyGruntbot_Slot6,
        entityStrategyGruntbot_Slot7,
        entityStrategyGruntbot_Slot8,
    };
    return &objectClass;
}

// 0x8247F858. The Xbox reads before pushSettings when its body's sizeKind is out of range; here it takes the first row.
int32_t entityStrategyGruntbot_Init(Object* object, const ObjCreateParams* params)
{
    constexpr float kHundredth = 0.01f;
    GruntbotStrategy* const self = Self(object);
    const auto* const own = static_cast<const GruntbotStrategyParams*>(params);
    Entity* const entity = self->entity;
    const int32_t row = Common_util_82548628(entity->body);
    const float* const push = own->pushSettings[row < 0 ? 0 : row];

    self->attackRange = own->attackRange;
    self->attackTimeLeft = own->attackDuration;
    self->attackDuration = own->attackDuration;
    self->targetDelay = own->targetDelay;
    self->attackLimit = own->attackLimit;
    self->alertStrategy = StrategyByName(own->alertStrategyName);
    self->attackStrategy = StrategyByName(own->attackStrategyName);
    self->retreatRangeSq = own->retreatRange * own->retreatRange;
    self->keepsAttacking = own->keepsAttacking;
    self->phaseInterval = own->phaseInterval;
    self->phaseDelay = 0.0f;
    self->lookBelowSteps = static_cast<int32_t>(Random() * static_cast<float>(kLookBelowEvery));
    self->lookBelowDistance = own->lookBelowDistance;
    self->takeOffDelay = own->takeOffDelay;
    self->minAlertDelay = own->minAlertDelay;
    self->maxAlertDelay = own->maxAlertDelay;
    self->alertDelayLeft = 0.0f;
    self->alertRange = own->alertRange;
    self->holderCount = 0;
    self->knockOutTime = own->knockOutTime;
    self->knockOutTimeLeft = 0.0f;
    ++entity->noCarryCount;
    self->hasLoweredCount = 0;
    self->throwSpeed = push[1] * kHundredth;
    self->otherThrowSpeed = push[2] * kHundredth;
    self->pushStrength = push[0];
    self->maxDistanceSq = own->maxDistance * own->maxDistance;
    self->returnCount = 0;
    self->returnLimit = static_cast<float>(own->returnLimit);
    self->flyHeight = own->flyHeight;
    self->flyRange = own->flyRange;
    self->fliesAfterFliers = own->fliesAfterFliers;
    self->fixedPhase = own->fixedPhase;
    if (own->guardsSetup)
    {
        self->fixedPhase = kGruntbotPhaseAir;
        self->guardsSetup = 1;
        SetFlag(entity->body, kActorBodyFlagIsGuardingSetupPosition);
    }
    const int32_t phase = self->fixedPhase ? self->fixedPhase : static_cast<int32_t>(kGruntbotPhaseWalk);
    if (phase >= kGruntbotPhaseWalk && phase <= kGruntbotPhaseAir)
        entityStrategyGruntbot_SetPhase(self, phase);

    self->pulseScale = 1.1f;
    self->previousPulse = 0.0f;
    self->startScale = entity->scaleZ;
    self->pulseCue = own->pulseCue;
    self->endStageTimeLeft = 1.0f;
    self->showsHealthBadge = 0;
    self->endStage = kDeathSlow;
    self->isEnding = 0;
    self->healthBadge = own->healthBadge;
    InlineArray_Init(&self->contacts, sizeof(GruntbotContact), kContactCapacity, 0);
    self->targetDelayLeft = 0.0f;
    entity->drawFlags |= kDrawFlag400000;
    if (entity->radiusScale == 1.0f)
        entity->radiusScale *= 2.0f;
    return 1;
}

// 0x8247FB30
void entityStrategyGruntbot_Destroy(Object* object)
{
    GruntbotStrategy* const self = Self(object);
    InlineArray_Free(&self->contacts);
    if (self->hasLoweredCount)
    {
        ++self->entity->noCarryCount;
        self->hasLoweredCount = 0;
    }
}

// 0x8247FB88
void entityStrategyGruntbot_Slot5(Object* object, Entity_AC4* mind, EntityAC8* body, Entity* entity,
                                  GameWorld* world)
{
    GruntbotStrategy* const self = Self(object);
    const bool held = self->currentStrategy == kActorStrategyCarried || self->currentStrategy == kActorStrategyKnockedDown;
    if (held && !Flag(body, kActorBodyFlagIsFrozen))
    {
        self->heldCalloutDelay -= entity->frameTime;
        if (self->heldCalloutDelay < 0.0f)
        {
            self->heldCalloutDelay = Random() + 0.5f;
            Common_util_82223698(entity, kCalloutHeld, nullptr);
        }
    }
    if (Common_util_82271610(entity, &self->phaseEffects))
        Common_util_823A7DB0(entity, &self->phaseEffects);
    entityStrategyGruntbot_Slot5_helper_824819E0(self);
    entityStrategyGruntbot_Slot5_helper_82481D18(self);

    if (!Common_util_822012A8(entity))
    {
        // What isn't active stays where it is in the air.
        if (self->phase == kGruntbotPhaseAir && !self->hangsInAir)
        {
            ReleaseHold(entity);
            entity->hasNewTarget = 1;
            entity->targetLinearDamping = 1.0f;
            entity->movesToTarget = 1;
            entity->unk5E4 = 0.7f;
            entity->turnsToTarget = 0;
            entity->targetLinearPeriod = 0.0f;
            entity->targetPosition = entity->position;
            self->hangsInAir = 1;
        }
        banjoactorStrategy_Slot5(object, mind, body, entity, world);
        return;
    }

    if (self->hangsInAir)
    {
        ReleaseHold(entity);
        self->hangsInAir = 0;
    }
    entityStrategyGruntbot_Slot5_helper_82481498(self);
    if (self->currentStrategy != kActorStrategyCarried && self->currentStrategy != kActorStrategyCelebrate &&
        self->currentStrategy != kActorStrategyKnockedDown && self->currentStrategy != kActorStrategyRetreat)
        CountDown(&self->targetDelayLeft, entity->frameTime);
    entityStrategyGruntbot_Slot5_helper_82481668(self);
    entityStrategyGruntbot_Slot5_helper(self);
    CountDown(&self->bootHitTime, entity->frameTime);
    if (self->bootHitTime == 0.0f)
        ClearFlag(body, kActorBodyFlagHitByBootInBox);

    const int32_t state = self->currentStrategy;
    const bool attacks = state >= kActorStrategyAttack && state <= kActorStrategyAttackFromVehicle &&
                         state != kActorStrategyAttackDiveBomb;
    if (IsKnocked(body) || (Flag(body, kActorBodyFlagIsInContainer) && !attacks) || Flag(body, kActorBodyFlagIsDizzy))
    {
        SetStateUnlessDying(self, kActorStrategyKnockedDown);
    }
    else if (self->guardsSetup && state != kActorStrategyCarried)
    {
        body->mover->goalPosition = Vec4{entity->placedPosition[0], entity->placedPosition[1], entity->placedPosition[2], 0.0f};
        body->mover->hasGoalPosition = 1;
    }

    const int32_t next = NextState(self, mind, body, entity);
    if (next != kActorStrategyNull)
        actorStrategy_SetState(self, next);
    banjoactorStrategy_Slot5(object, mind, body, entity, world);
}

// 0x824805E0
void entityStrategyGruntbot_Slot6(Object* object, Entity_AC4* mind, EntityAC8*, Entity* entity, GameWorld*)
{
    GruntbotStrategy* const self = Self(object);
    void* const own = entity->rigidBody;
    const auto* const end = InlineArray_End<GruntbotContact>(self->contacts);
    for (const auto* it = InlineArray_Begin<GruntbotContact>(self->contacts); it < end; ++it)
    {
        if (!it->rigidBody)
            continue;
        const uint8_t type = HavokEntity_MotionType(it->rigidBody);
        if (type == kMotionTypeFixed || type == kMotionTypeKeyframed)
            continue;
        if (HavokEntity_HasProperty(it->rigidBody, kPropertyActorBody))
            entityStrategyGruntbot_Slot6_helper(self, it);
        else
            entityStrategyGruntbot_Slot6_helper_82481900(self, it);
    }
    ClearContacts(self);
    entityStrategyGruntbot_Slot6_helper_82481E40(self);

    if (self->currentStrategy == kActorStrategyAttackAttachedToVehicle || self->currentStrategy == kActorStrategyCarried ||
        self->currentStrategy == kActorStrategyKnockedDown)
    {
        if (own && !hkpEntity_IsActive(own))
            hkpEntity_Activate(own);
    }
    else if (self->currentStrategy == kActorStrategyReturnToSetupPosition && !HasGoals(mind))
    {
        if (mind->lastGoalResult == kActorGoalDone)
        {
            entityStrategyGruntbot_SetPhase(self, entityStrategyGruntbot_SelectPhase(self));
            actorStrategy_SetState(self, kActorStrategyFar);
        }
        else
        {
            actorStrategy_SetState(self, kActorStrategyReturnToSetupPosition);
        }
    }
}

// 0x82480738
void entityStrategyGruntbot_HandleMessage(Object* object, void* message)
{
    GruntbotStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    banjoactorStrategy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgAvatarCarryActionAdded:
        self->knockOutTimeLeft = self->knockOutTime;
        ++self->holderCount;
        Common_util_82223698(entity, kCalloutCarried, nullptr);
        SetStateUnlessDying(self, kActorStrategyCarried);
        break;
    case kMsgAvatarCarryActionLost:
        --self->holderCount;
        break;
    case kMsgAvatarHitByActor:
    {
        auto* const hit = static_cast<WorldMessageHitByActor*>(message);
        if (!actorStrategy_util_823A49F0(self))
            banjoactorBody_util_823CCC80(entity->body, hit);
        hit->wasTaken = 1;
        break;
    }
    case kMsgActorFindAttackReaction:
    {
        auto* const ask = static_cast<AttackReactionMessage*>(message);
        if (ask->asker == entity && ask->source->attackKind == kAttackKindOwn)
            break;
        const Entity* const attacker = ask->source->hitter;
        if (self->holderCount > 0 || (self->currentStrategy == kActorStrategyAttack && self->keepsAttacking && ask->asker == entity) ||
            (attacker->targetBox && !attacker->targetBox->kind && attacker != entity && attacker->body->physicsKind == 1))
            ask->reaction = 0;
        else if (ask->source->attacker && ask->source->attacker->body->attackingCount)
            ask->reaction = 4;
        else if (ask->source->isThrowContact)
            ask->reaction = 2;
        else
            break;
        ask->isAnswered = 1;
        break;
    }
    case kObjMsgSceneAvatarRemoved:
        RemoveContacts(self, static_cast<const WorldMessageAvatarInserted*>(message)->object, nullptr);
        break;
    case kObjMsgSceneBegin:
        self->phaseDelay = 0.0f;
        entityStrategyGruntbot_SetPhase(self, entityStrategyGruntbot_SelectPhase(self));
        if (Common_util_822012A8(entity))
            actorStrategy_SetState(self, self->entryStrategy);
        break;
    case kObjMsgSceneEnd:
        Common_util_821B6020(entity, &self->endEffects);
        EndEffects(self);
        break;
    case kObjMsgSceneRigidBodyRemoved:
        if (const void* const body = static_cast<const WorldMessageRigidBody*>(message)->body)
            RemoveContacts(self, nullptr, body);
        else
            ClearContacts(self);
        break;
    case kMsgBanjoActorGruntbotActivateDeathRoutine:
        entity->body->health = 0.0f;
        self->endStage = kDeathFast;
        self->endStageTimeLeft = static_cast<const DeathRoutineMessage*>(message)->duration;
        self->diesWithoutHealth = 1;
        break;
    case kMsgBanjoActorGruntbotChallengeSetup:
    {
        const auto* const setup = static_cast<const ChallengeSetupMessage*>(message);
        if (entity->gameRef == setup->challengeBits && setup->targetLimit)
            self->maxTargetPursuers = setup->targetLimit;
        break;
    }
    case kVehicleMsgHitByEMP:
        // The Xbox leaves out one from an avatar whose mind is the entity, which never is.
        SetStateUnlessDying(self, kActorStrategyCarried);
        self->knockOutTimeLeft += static_cast<const VehicleMessageEMP*>(message)->duration;
        break;
    case kMsgBanjoAvatarInContainer:
        self->knockOutTimeLeft = self->knockOutTime;
        break;
    case kVehicleMsgShouldApplyContainerEffect:
        if (self->currentStrategy != kActorStrategyKnockedDown && self->currentStrategy != kActorStrategyCarried)
            static_cast<VehicleMessageContainerEffect*>(message)->shouldApply = 0;
        break;
    case kObjMsgBanjoAvatarStickyBallAttach:
        ++self->holderCount;
        break;
    case kObjMsgBanjoAvatarStickyBallDetach:
        self->knockOutTimeLeft = self->knockOutTime;
        --self->holderCount;
        break;
    case kObjMsgBanjoAvatarGrabIsConnectorAttachmentStillValid:
        static_cast<WorldMessageStillValid*>(message)->isValid = !entity->buggy;
        break;
    case kMsgBanjoSceneGruntbotActivated:
    {
        const auto* const activated = static_cast<const GruntbotActivatedMessage*>(message);
        Entity_AC4* const mind = entity->mind;
        if (activated->finder == entity || !activated->target || (mind->target && mind->target != activated->target) ||
            (self->currentStrategy != kActorStrategyFar && self->currentStrategy != kActorStrategyWait))
            break;
        self->alertDelayLeft = RandomBetween(self->minAlertDelay, self->maxAlertDelay);
        Common_util_8227E238(mind, activated->target, 0);
        self->isAlertedByOther = 1;
        break;
    }
    default:
        break;
    }
}

// 0x82480C70
void entityStrategyGruntbot_Slot7(Object* object, int32_t state, int32_t old)
{
    GruntbotStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    Entity_AC4* const mind = entity->mind;
    EntityAC8* const body = entity->body;
    switch (state)
    {
    case kActorStrategyAlert:
        entityStrategyGruntbot_Slot7_helper(mind, self->phase, "alert", "alertair", "alertwater", nullptr, nullptr,
                                            nullptr);
        if (self->isAlertedByOther)
        {
            self->isAlertedByOther = 0;
        }
        else
        {
            GruntbotActivatedMessage message;
            WorldMessage_Init(&message, kMsgBanjoSceneGruntbotActivated);
            message.finder = entity;
            message.target = mind->target;
            Common_util_82395158(entity->world, self->alertRange, &message, &entity->position, 1);
        }
        break;
    case kActorStrategyApproach:
        entityStrategyGruntbot_SetPhase(self, kGruntbotPhaseWalk);
        PlayAction(mind, "approach");
        break;
    case kActorStrategyApproachFly:
        entityStrategyGruntbot_SetPhase(self, kGruntbotPhaseAir);
        PlayAction(mind, "approachair");
        break;
    case kActorStrategyApproachSwim:
        entityStrategyGruntbot_SetPhase(self, kGruntbotPhaseWater);
        PlayAction(mind, "approachwater");
        break;
    case kActorStrategyAttack:
        PlayAction(mind, "attack");
        break;
    case kActorStrategyAttackAttachToVehicle:
        PlayAction(mind, "attackVehicle");
        break;
    case kActorStrategyCelebrate:
        PlayAction(mind, "cheer");
        break;
    case kActorStrategyCarried:
        if (self->guardsSetup)
            ReleaseHold(entity);
        ++self->busyCount;
        if (!Flag(body, kActorBodyFlagIsDizzy))
        {
            Common_util_8227E078(mind, nullptr);
            PlayAction(mind, "carried");
        }
        ++body->mover->playsImpactCallout;
        break;
    case kActorStrategyDetachedFromVehicle:
        body->mover->followedEntity = nullptr;
        body->mover->followPoint = Vec4{};
        break;
    case kActorStrategyDroneAction:
        break;
    case kActorStrategyDying:
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    case kActorStrategyEvade:
        Common_util_8227E078(mind, nullptr);
        entityStrategyGruntbot_Slot7_helper(mind, self->phase, "evade", "evadeair", "evadewater", "evadebuggy", nullptr,
                                            "evadeplane");
        break;
    case kActorStrategyFar:
        self->returnCount = 0;
        if (!self->guardsSetup)
            entityStrategyGruntbot_Slot7_helper(mind, self->phase, "wander", "wanderair", "wanderwater", "wanderbuggy",
                                                "wanderboat", "wanderplane");
        break;
    case kActorStrategyKnockedDown:
        if (self->guardsSetup)
            ReleaseHold(entity);
        Common_util_8227E078(mind, nullptr);
        ++self->busyCount;
        EndEffects(self);
        ++body->mover->playsImpactCallout;
        break;
    case kActorStrategyRetreat:
        SetFlag(body, kActorBodyFlagIsRetreating);
        entityStrategyGruntbot_Slot7_helper(mind, self->phase, "retreat", "retreatair", "retreatwater", nullptr, nullptr,
                                            nullptr);
        break;
    case kActorStrategyReturnToSetupPosition:
        self->isWarpingBack = 0;
        if (self->returnLimit == -1.0f || static_cast<float>(self->returnCount++) < self->returnLimit)
        {
            entityStrategyGruntbot_Slot7_helper(mind, self->phase, "returntosetupposition", "returntosetuppositionair",
                                                "returntosetuppositionwater", nullptr, nullptr, nullptr);
        }
        else
        {
            PlayAction(mind, "warptosetupposition");
            self->isWarpingBack = 1;
        }
        EndEffects(self);
        break;
    case kActorStrategyWait:
        entityStrategyGruntbot_Slot7_helper(mind, self->phase, "wait", "waitair", "waitwater", "wait", "wait", nullptr);
        break;
    default:
        actorStrategy_Slot7(object, state, old);
        break;
    }
}

// 0x82481130
void entityStrategyGruntbot_Slot8(Object* object, int32_t old, int32_t state)
{
    GruntbotStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    Entity_AC4* const mind = entity->mind;
    entity->isPlayerNear = 1;
    switch (old)
    {
    case kActorStrategyApproach:
    case kActorStrategyApproachFly:
    case kActorStrategyApproachSwim:
        if (state == kActorStrategyAttack)
        {
            self->attackTimeLeft = self->attackDuration;
            self->attackTimedOut = 0;
            self->attackCount = 0;
        }
        break;
    case kActorStrategyAttack:
    case kActorStrategyAttackAttachedToVehicle:
        self->targetDelayLeft = self->targetDelay;
        if (state != kActorStrategyAttack && state != kActorStrategyCelebrate)
            DropTarget(mind);
        break;
    case kActorStrategyCarried:
        --self->busyCount;
        --entity->body->mover->playsImpactCallout;
        break;
    case kActorStrategyCelebrate:
        if (state != kActorStrategyRetreat)
            DropTarget(mind);
        break;
    case kActorStrategyDriveBuggy:
        self->attackTimeLeft = self->attackDuration;
        break;
    case kActorStrategyEvade:
        DropTarget(mind);
        break;
    case kActorStrategyKnockedDown:
        --self->busyCount;
        entityStrategyGruntbot_SetPhase(self, self->phase);
        --entity->body->mover->playsImpactCallout;
        break;
    case kActorStrategyRetreat:
        DropTarget(mind);
        ClearFlag(entity->body, kActorBodyFlagIsRetreating);
        break;
    case kActorStrategyReturnToSetupPosition:
        entityStrategyGruntbot_SetPhase(self, self->phase);
        break;
    case kActorStrategyDying:
    case kActorStrategyExitExclusionRegion:
    case kActorStrategyStall:
        --self->busyCount;
        break;
    default:
        break;
    }
}

// 0x824812F8. A target it had that is down is still given, though its mind has let go of it.
TargetBox* entityStrategyGruntbot_util_824812F8(GruntbotStrategy* self, Entity_AC4* mind)
{
    if (TargetBox* const target = mind->target)
    {
        if (IsDown(target))
            DropTarget(mind);
        return target;
    }
    TargetBox* const found = Common_util_82274130(self);
    if (!found || (self->attackStrategy == kActorStrategyAttackAttachToVehicle && OnFoot(found)) || IsDown(found))
        return nullptr;
    Common_util_8227E238(mind, found, 0);
    if (!found->kind)
        mind->focusEntity = found->entity;
    return found;
}

// 0x82481410
void entityStrategyGruntbot_Slot5_helper_82481410(GruntbotStrategy* self)
{
    if (self->targetDelayLeft != 0.0f)
        return;
    self->searchDelay -= self->entity->frameTime;
    if (self->searchDelay >= 0.0f)
        return;
    entityStrategyGruntbot_util_824812F8(self, self->entity->mind);
    self->searchDelay = kLookPeriod;
}

// 0x82481498
void entityStrategyGruntbot_Slot5_helper_82481498(GruntbotStrategy* self)
{
    Entity* const entity = self->entity;
    const EntityAC8* const body = entity->body;
    if (Flag(body, kActorBodyFlagIsDizzy) || Flag(body, kActorBodyFlagIsFrozen) ||
        Flag(body, kActorBodyFlagIsInKnockDown) || Flag(body, kActorBodyFlagIsInContainer) || self->knockOutTimeLeft > 0.0f)
    {
        if (Flag(body, kActorBodyFlagCanBeFlipped) && !self->hasLoweredCount)
        {
            --entity->noCarryCount;
            self->hasLoweredCount = 1;
        }
    }
    else if (self->hasLoweredCount)
    {
        ++entity->noCarryCount;
        self->hasLoweredCount = 0;
    }
    if (self->holderCount && self->currentStrategy != kActorStrategyCarried)
        SetStateUnlessDying(self, kActorStrategyCarried);
    if (!self->holderCount && !Flag(body, kActorBodyFlagIsInContainer))
        CountDown(&self->knockOutTimeLeft, entity->frameTime);
}

// 0x824815D0
bool entityStrategyGruntbot_Slot5_helper_824815D0(const GruntbotStrategy* self)
{
    if (!Target(self->entity))
        return false;
    const bool more = self->attackCount < self->attackLimit;
    if (self->attackTimeLeft < 0.0f)
        return self->attackLimit == -1 || more;
    if (self->attackLimit == -1)
        return self->attackTimeLeft != 0.0f;
    return self->attackTimeLeft > 0.0f && more;
}

// 0x82481668
void entityStrategyGruntbot_Slot5_helper_82481668(GruntbotStrategy* self)
{
    Entity* const entity = self->entity;
    EntityAC8* const body = entity->body;
    if (!Flag(body, kActorBodyFlagPushAgainstContactAvatars))
        return;
    const auto* contact = InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts);
    const auto* const end = InlineArray_End<CollisionContactRecord>(entity->collisionInfo.records);
    for (const auto* it = InlineArray_Begin<CollisionContactRecord>(entity->collisionInfo.records); it < end; ++it, ++contact)
    {
        const auto* const other = static_cast<const Entity*>(it->otherEntity);
        if (!other)
            continue;
        if (it->flags & kContactFromBoot)
        {
            self->bootHitTime = Math_Remap(contact->impulse, 0.0f, 100.0f, 0.2f, 1.0f);
            SetFlag(body, kActorBodyFlagHitByBootInBox);
            continue;
        }
        if (Flag(body, kActorBodyFlagHitByBootInBox) || (it->flags & kContactsSkipped) || body->rideVehicle == other ||
            (other->type == entity->type && Flag(other->body, kActorBodyFlagIsGruntbotNudger)))
            continue;
        if (Dot3(contact->normal, entity->velocity) >= 0.0f)
            continue;
        auto* const pushed = static_cast<GruntbotContact*>(InlineArray_Push(&self->contacts));
        pushed->entity = static_cast<Entity*>(contact->otherEntity);
        pushed->normal = Vec4{contact->normal.x, 0.0f, contact->normal.z, 0.0f};
        pushed->rigidBody = contact->otherBody;
    }
}

// 0x82481830
void entityStrategyGruntbot_Slot6_helper(GruntbotStrategy* self, const GruntbotContact* contact)
{
    Entity* const entity = self->entity;
    WorldMessageApplyVelocity message;
    WorldMessage_Init(&message, kObjMsgBanjoActorApplyVelocityAccumulator);
    const float speed = -(std::max(self->throwSpeed, self->otherThrowSpeed) * entity->mass);
    message.velocity = Vec4{contact->normal.x * speed, 0.0f, contact->normal.z * speed, contact->normal.w * speed};
    message.wearsOff = 1;
    message.source = entity;
    message.wasTaken = 0;
    entity_strategy::Send(contact->entity, &message);
}

// 0x82481900
void entityStrategyGruntbot_Slot6_helper_82481900(GruntbotStrategy* self, const GruntbotContact* contact)
{
    Entity* const entity = self->entity;
    const float impulse = -(entity->mass * self->pushStrength);
    actor_state::StateEntityMessage message;
    WorldMessage_Init(&message, kVehicleMsgAvatarBeingPushed);
    message.entity = entity;
    entity_strategy::Send(contact->entity, &message);
    const Vec4 away = Vec3_Normalize(contact->normal);
    const Vec4 push = {away.x * impulse, away.y * impulse, away.z * impulse, away.w * impulse};
    hkpRigidBody_applyLinearImpulse(contact->rigidBody, &push);
}

// 0x824819E0. Its colour pulses and it swells with each pulse, quicker and quicker, until it explodes.
void entityStrategyGruntbot_Slot5_helper_824819E0(GruntbotStrategy* self)
{
    constexpr float kSlowPulse = 1.5f;
    constexpr float kFastPulse = 0.1f;
    constexpr float kQuickenTime = 0.75f;
    constexpr float kFastTime = 0.5f;
    constexpr float kHalfTurn = 0.5f;
    constexpr float kPulseStrength = 0.1f;
    Entity* const entity = self->entity;
    EntityAC8* const body = entity->body;
    const bool spent = !body->regeneratesHealth && body->health == 0.0f && body->maxHealth != 0.0f;
    if ((spent || (body->maxHealth == 0.0f && self->diesWithoutHealth)) && !Flag(body, kActorBodyFlagIsDying))
    {
        SetFlag(body, kActorBodyFlagIsDying);
        entityStateKnockDown_util(body);
        if (!self->isEnding)
        {
            self->isEnding = 1;
            if (entity->targetBox)
                Common_util_823A0B18(entity->targetBox);
            if (entity->world)
                Common_util_8229C850(entity->callouts, kCalloutDying, Group822755D0_823A8098, nullptr, entity,
                                     &self->endEffects);
        }
    }
    if (!Flag(body, kActorBodyFlagIsDying))
        return;

    Common_util_823A7DB0(entity, &self->endEffects);
    switch (self->endStage)
    {
    case kDeathSlow:
        self->pulseTime = kSlowPulse;
        break;
    case kDeathQuickens:
        self->pulseTime = Math_Remap(self->endStageTimeLeft, 0.0f, kQuickenTime, kFastPulse, kSlowPulse);
        break;
    case kDeathFast:
        self->pulseTime = kFastPulse;
        break;
    default:
        break;
    }
    const Vec4 colour = {4.0f, 1.0f, 1.0f, 1.0f};
    avatar_SetTintColor(entity, &colour, 1.0f, 1);
    ModelInstance* const model = Model(entity);
    ModelInstance_SetGlow(model, kPulseStrength, self->pulseTime, 1, 1);
    const float at = model->pulsePosition;
    if (at > kHalfTurn && self->previousPulse < kHalfTurn && self->pulseCue)
        scene_control::PlayCue(entity->world, &self->pulseCue);
    const float wave = Math_Sin_8221C130(Math_Remap(at, 0.0f, 1.0f, 0.0f, kTwoPi));
    Common_util_822BA900(entity, Math_Remap(wave, -1.0f, 1.0f, self->startScale, self->pulseScale * self->startScale), 0);

    self->endStageTimeLeft -= entity->frameTime;
    if (self->endStageTimeLeft < 0.0f && at < kHalfTurn && self->previousPulse > kHalfTurn)
    {
        switch (self->endStage)
        {
        case kDeathSlow:
            self->endStage = kDeathQuickens;
            self->endStageTimeLeft = kQuickenTime;
            break;
        case kDeathQuickens:
            self->endStage = kDeathFast;
            self->endStageTimeLeft = kFastTime;
            break;
        case kDeathFast:
            Common_util_82223698(entity, kCalloutGone, nullptr);
            Common_util_823A3140(entity);
            break;
        default:
            break;
        }
    }
    self->previousPulse = at;
}

// 0x82481D18
void entityStrategyGruntbot_Slot5_helper_82481D18(GruntbotStrategy* self)
{
    Entity* const entity = self->entity;
    const EntityAC8* const body = entity->body;
    const Entity* const player = Common_util_821F4D38(entity->world);
    ObjectHealthBadges* const badges = entity->world->level->display->healthBadges;
    if (!self->healthBadge || !player)
        return;
    const bool unhurt = body->maxHealth == 0.0f || body->health / body->maxHealth == 1.0f || body->health == 0.0f;
    const Entity* const buggy = entity->buggy;
    const bool hidden = DistanceSq(entity->position, player->position) >= kBadgeDistanceSq ||
                        (unhurt && (!buggy || buggy->buggyHealth == kNotDrivenHealth));
    if (hidden && self->showsHealthBadge)
    {
        Common_util_825564F8(badges, reinterpret_cast<Object*>(entity));
        self->showsHealthBadge = 0;
    }
    else if (!hidden && !self->showsHealthBadge)
    {
        self->showsHealthBadge = 1;
        Common_util_82556318(badges, reinterpret_cast<Object*>(entity), &self->healthBadge);
    }
}

// 0x82481E40
void entityStrategyGruntbot_Slot6_helper_82481E40(GruntbotStrategy* self)
{
    const Entity* const entity = self->entity;
    if (self->fixedPhase)
        return;
    CountDown(&self->phaseDelay, entity->frameTime);
    switch (self->phase)
    {
    case kGruntbotPhaseWalk:
        if (entityStrategyGruntbot_shared_8253B640(self))
            entityStrategyGruntbot_SetPhase(self, kGruntbotPhaseAir);
        else if (self->phaseDelay == 0.0f && InWater(entity))
            entityStrategyGruntbot_SetPhase(self, kGruntbotPhaseWater);
        break;
    case kGruntbotPhaseWater:
        if (!entity->isProbeInWater)
            entityStrategyGruntbot_SetPhase(self, entityStrategyGruntbot_shared_8253B640(self) ? kGruntbotPhaseAir
                                                                                               : kGruntbotPhaseWalk);
        break;
    case kGruntbotPhaseAir:
        if (self->phaseDelay != 0.0f)
            break;
        if (InWater(entity))
        {
            entityStrategyGruntbot_SetPhase(self, kGruntbotPhaseWater);
            break;
        }
        if (++self->lookBelowSteps <= kLookBelowEvery)
            break;
        self->lookBelowSteps = 0;
        if (SolidBelow(self))
            entityStrategyGruntbot_SetPhase(self, kGruntbotPhaseWalk);
        break;
    default:
        break;
    }
}

// 0x82482110
void entityStrategyGruntbot_Slot5_helper_82482110(GruntbotStrategy* self)
{
    Entity_AC4* const mind = self->entity->mind;
    if (const TargetBox* const target = mind->target)
    {
        if ((self->searchFlags & kSearchVehicleTargets) && OnFoot(target))
            DropTarget(mind);
        if (IsDown(target))
            DropTarget(mind);
    }
    int32_t approach = self->currentStrategy;
    if (self->phase == kGruntbotPhaseWalk)
        approach = kActorStrategyApproach;
    else if (self->phase == kGruntbotPhaseWater)
        approach = kActorStrategyApproachSwim;
    else if (self->phase == kGruntbotPhaseAir)
        approach = kActorStrategyApproachFly;
    if (approach != self->currentStrategy)
        actorStrategy_SetState(self, approach);
    else if (!mind->target)
        actorStrategy_SetState(self, kActorStrategyFar);
    else if (entityStrategyGruntbot_util_8253B530(mind->entity, self))
        actorStrategy_SetState(self, self->attackStrategy);
    else if (!HasGoals(mind))
        actorStrategy_SetState(self, self->currentStrategy);
}

// 0x824822A8
void entityStrategyGruntbot_SetPhase(GruntbotStrategy* self, int32_t phase)
{
    Entity* const entity = self->entity;
    EntityAC8* const body = entity->body;
    self->phaseDelay = self->phaseInterval;
    EndEffects(self);
    self->phase = phase;
    int32_t mode; // its body's bodyMode there
    switch (phase)
    {
    case kGruntbotPhaseWalk:
        self->takeOffDelayLeft = self->takeOffDelay;
        EndEffects(self);
        entityStrategyCoaster_util(entity, 1);
        mode = 2;
        break;
    case kGruntbotPhaseWater:
        entityStrategyGruntbot_shared_helper(self, 1);
        entityStrategyCoaster_util(entity, 1);
        mode = 3;
        break;
    case kGruntbotPhaseAir:
        entityStrategyGruntbot_shared_helper(self, 1);
        entityStrategyCoaster_util(entity, 0);
        mode = 1;
        break;
    default:
        return;
    }
    if (body->bodyMode != mode)
        body->wantedBasis = mode;
    body->mover->deathState = phase == kGruntbotPhaseAir ? kFlyCallout : kMoveCallout;
}

// 0x82482400
void entityStrategyGruntbot_Slot7_helper(Entity_AC4* mind, int32_t phase, const char* walk, const char* air,
                                         const char* water, const char* buggy, const char* boat, const char* plane)
{
    const char* name = nullptr;
    if (const Entity* const driven = mind->entity->buggy)
    {
        if (driven->buggyKind == kBuggyCar)
            name = buggy;
        else if (driven->buggyKind == kBuggyPlane)
            name = plane;
        else if (driven->buggyKind == kBuggyBoat)
            name = boat;
    }
    else if (phase == kGruntbotPhaseWalk)
    {
        name = walk;
    }
    else if (phase == kGruntbotPhaseWater)
    {
        name = water;
    }
    else if (phase == kGruntbotPhaseAir)
    {
        name = air;
    }
    if (name)
        PlayAction(mind, name);
}

// 0x824824C8
void entityStrategyGruntbot_shared_helper(GruntbotStrategy* self, int32_t on)
{
    Entity* const entity = self->entity;
    if (!on)
    {
        EndEffects(self);
        return;
    }
    if (Common_util_82271610(entity, &self->phaseEffects))
        return;
    if (entity->world)
        Common_util_8229C850(entity->callouts, self->phase == kGruntbotPhaseAir ? kCalloutHovers : kCalloutSwims,
                             Group822755D0_823A8098, nullptr, entity, &self->phaseEffects);
    Common_util_82223698(entity, kCalloutEffectsStart, nullptr);
}

// 0x82482590
bool entityStrategyGruntbot_Slot5_helper_82482590(GruntbotStrategy* self)
{
    const Entity* const entity = self->entity;
    const EntityAC8* const body = entity->body;
    if (Flag(body, kActorBodyFlagIsDizzy) || Flag(body, kActorBodyFlagIsInKnockDown) ||
        Flag(body, kActorBodyFlagIsBeingHit))
        actorStrategy_SetState(self, kActorStrategyFar);
    const bool over = self->attackTimeLeft >= 0.0f && CountDown(&self->attackTimeLeft, entity->frameTime);
    if (over)
        self->attackTimedOut = 1;
    return over || !HasGoals(entity->mind);
}

// 0x82482650
int32_t entityStrategyGruntbot_SelectPhase(GruntbotStrategy* self)
{
    if (self->fixedPhase)
        return self->fixedPhase;
    if (entityStrategyGruntbot_shared_8253B640(self) || !entityStrategyGruntbot_shared_helper_8253B838(self, true))
        return kGruntbotPhaseAir;
    return self->phaseDelay == 0.0f && InWater(self->entity) ? kGruntbotPhaseWater : kGruntbotPhaseWalk;
}

// 0x82281A80
void entityStrategyGruntbot_Slot5_helper(Entity_AC0* strategy)
{
    Entity* const entity = strategy->entity;
    const EntityAC8* const body = entity->body;
    Entity_AC4* const mind = entity->mind;
    if ((Flag(body, kActorBodyFlagIsAttachedToAttachAvatar) && body->attackingCount) || !mind->target || strategy->engageRange == 0.0f)
        return;
    const Vec4 middle = BoxMiddle(mind->target);
    const bool inReach = !entity->targetShape || (strategy->searchFlags & kSearchOutsideShapes)
                             ? DistanceSq(entity->position, middle) <= strategy->engageRange * strategy->engageRange
                             : LevelShape_ContainsPoint(&middle, entity->targetShape) != 0;
    if (!inReach)
        Common_util_8227E238(mind, nullptr, 0);
}

// 0x8253B530
bool entityStrategyGruntbot_util_8253B530(const Entity* entity, const GruntbotStrategy* self)
{
    const TargetBox* const target = entity->mind->target;
    if (!target)
        return false;
    float distance = Distance(entity->position, target->shape.base) - Reach(entity) - Reach(target->entity);
    if (entity->buggy)
        distance -= Reach(entity->buggy);
    return distance <= self->attackRange;
}

// 0x8253B640
bool entityStrategyGruntbot_shared_8253B640(GruntbotStrategy* self)
{
    constexpr uint32_t kRideFloorBits = 0x78; // in a vehicle's vehicleState
    constexpr uint32_t kRideFrozen = 0x400;
    const Entity* const entity = self->entity;
    const EntityAC8* const body = entity->body;
    const Entity_AC4* const mind = entity->mind;
    const bool grounded = Flag(body, kActorBodyFlagIsOnTheFloor);
    if (self->phaseDelay != 0.0f)
        return false;
    if (self->currentStrategy == kActorStrategyApproach && !grounded && CountDown(&self->takeOffDelayLeft, entity->frameTime))
        return true;
    const TargetBox* const target = Target(entity);
    if (target && !target->kind)
    {
        const Entity* const ride = target->entity->ride;
        const bool stays = grounded || (ride && (ride->vehicleState & kRideFloorBits));
        if (!stays)
        {
            if (ride && (ride->vehicleState & kRideFrozen) && Common_util_821DF078(ride) == 1 && self->fliesAfterFliers)
                return true;
            if (Distance(entity->position, target->shape.base) < self->flyRange &&
                target->shape.base.y - entity->position.y > self->flyHeight)
                return true;
        }
    }
    if (mind->path)
        return true;
    return body->mover->isPowered && !entity->isProbeInWater && !grounded;
}

// 0x8253B838
bool entityStrategyGruntbot_shared_helper_8253B838(GruntbotStrategy* self, bool force)
{
    if (self->phaseDelay != 0.0f && !force)
        return false;
    if (++self->lookBelowSteps <= kLookBelowEvery && !force)
        return false;
    self->lookBelowSteps = 0;
    return SolidBelow(self);
}

// 0x82482700
const ObjectClass* EntityStrategyGruntbotCharger_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyGruntbot_GetSize, ObjectClass_ReturnOne, ObjectClass_DoNothing,
         entityStrategyGruntbotCharger_HandleMessage, nullptr},
        entityStrategyGruntbot_Slot5,
        entityStrategyGruntbot_Slot6,
        entityStrategyGruntbot_Slot7,
        entityStrategyGruntbot_Slot8,
    };
    return &objectClass;
}

// 0x82482FF0
void entityStrategyGruntbotCharger_HandleMessage(Object* object, void* message)
{
    GruntbotStrategy* const self = Self(object);
    entityStrategyGruntbot_HandleMessage(object, message);
    Entity* const entity = self->entity;
    if (static_cast<const WorldMessage*>(message)->type != kMsgActorFindAttackReaction || !entity->body->attackingCount)
        return;
    auto* const ask = static_cast<AttackReactionMessage*>(message);
    Entity_AC4* const mind = entity->mind;
    const Entity* const target = mind->target ? mind->target->entity : nullptr;
    if (ask->isAnswered || !target)
        return;
    if (ask->asker == entity && ask->source->hitter == target)
    {
        ask->reaction = 0;
        ask->isAnswered = 1;
    }
    else if (ask->source->hitter == target || ask->asker == target)
    {
        ask->reaction = 2;
        ask->isAnswered = 1;
        DropTarget(mind);
        Common_util_8227E078(mind, nullptr);
        actorStrategy_SetState(self, kActorStrategyFar);
    }
}
