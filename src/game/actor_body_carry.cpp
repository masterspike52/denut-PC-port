#include "game/actor_body_carry.h"

#include "core/memory.h"
#include "core/string_util.h"
#include "game/actor_body_banjo.h"
#include "game/animation.h"
#include "game/entity.h"
#include "game/entity_states.h"
#include "game/level_script.h"
#include "game/multiplayer.h"
#include "game/state_attack.h"
#include "game/state_common.h"
#include "game/ui.h"
#include "game/vehicle_spawn.h"

using namespace actor_state;

namespace
{
constexpr size_t kNameSize = 64;
constexpr float kFadeTime = 0.2f;

// BuddyCarryAnimSet::phase.
constexpr int32_t kSetIdle = 1;
constexpr int32_t kSetStart = 2;
constexpr int32_t kSetHold = 3;
constexpr int32_t kSetEnd = 4;

// BuddyCarryAnimSet::playedSet.
constexpr int32_t kPlayUsual = 1;
constexpr int32_t kPlayWaterBased = 2;
constexpr int32_t kPlayCarry = 3;
constexpr int32_t kPlayTightRope = 4;

// BuddyCarryAnimSet::carryKind; 1 is for pushing and for its isTilted.
constexpr int32_t kCarryLedge = 2;
constexpr int32_t kCarrySwimming = 3;
constexpr int32_t kCarryWalking = 4;

const int32_t kDialogOrStandingFlags[2] = {kActorBodyFlagIsInDialog, kActorBodyFlagIsStanding}; // 0x82121C0C
const int32_t kCarryingFlags[3] = {kActorBodyFlagIsCarrying, kActorBodyFlagIsPickingUp, kActorBodyFlagWrenchItActive}; // 0x82121C14

const char* Suffix(const ActorBody* body)
{
    return body->hasAnimationSuffix ? body->animationSuffix : nullptr;
}

int32_t CarryKind(const ActorBody* body)
{
    if (Flag(body, kActorBodyFlagIsGrabbingLedge))
        return kCarryLedge;
    if (Flag(body, kActorBodyFlagIsPushing))
        return 1;
    if (Flag(body, kActorBodyFlagIsWalking))
        return kCarryWalking;
    if (Flag(body, kActorBodyFlagIsSwimmingSurface))
        return kCarrySwimming;
    return body->isTilted != 0;
}

// Another thing keeps the set going, or stops doing so.
void Hold(BuddyCarryAnimSet* set, uint8_t hidesForCarry)
{
    if (!set->holdCount)
    {
        set->hidesForCarry = hidesForCarry;
        set->fadesAfterStart = 0;
    }
    ++set->holdCount;
}

// Whether the slot's animation is over, or it has none.
bool SlotOver(const Entity* entity, int32_t slot)
{
    const Animation* const animation = entity->animSlots ? entity->animSlots->slots[slot]->animation : nullptr;
    return !animation || Animation_IsFinished(animation);
}

void PutModelValues(Entity* entity, const BuddyCarryAnimSet* set)
{
    Entity_SetModelValue(entity, set->hideValue, set->isHidden, true);
    Entity_SetModelValue(entity, set->carryHideValue, set->isCarryHidden, true);
}

// Keeps the carry's animation at the time and speed of the entity's own.
void FollowPrimary(Entity* entity, const EntityAnimEntry* animation)
{
    const int32_t slot = animation->slot;
    Avatar_SetAnimLayerTime(entity, slot, Actor_GetPrimaryAnimTime(entity));
    Actor_SetAnimSlotDuration(entity, slot, Actor_GetAnimSlotDuration(entity, 0));
}

void StepHold(ActorBody* body, BuddyCarryAnimSet* set)
{
    Entity* const entity = body->entity;
    if (set->wantedSet && set->playedSet != set->wantedSet)
    {
        banjoactorBody_EndBuddyAnim(body, set);
        return;
    }
    if (set->playedSet == kPlayCarry)
    {
        if (set->wantedSet != kPlayCarry && !actorBody_HasAnyFlag(body, kCarryingFlags, 3))
        {
            if (Flag(body, kActorBodyFlagIsOnTightRope))
                set->playedSet = kPlayTightRope;
            else
                banjoactorBody_EndBuddyAnim(body, set);
            return;
        }
        const int32_t kind = CarryKind(body);
        if (kind != set->carryKind)
            banjoactorBody_LoopBuddyCarryAnim(body, kind);
        if (set->carryKind == kCarrySwimming)
        {
            FollowPrimary(entity, set->swimLoop);
        }
        else if (set->carryKind == kCarryWalking)
        {
            if (set->walkIndex != set->wantedWalkIndex)
            {
                Entity_PlayAnimEntry(entity, set->walkLoops[set->wantedWalkIndex]);
                set->walkIndex = set->wantedWalkIndex;
            }
            FollowPrimary(entity, set->walkLoops[set->walkIndex]);
        }
    }
    if (!set->holdCount)
        banjoactorBody_EndBuddyAnim(body, set);
}
} // namespace

// 0x823CC0A0
void banjoactorBody_CreateCarryAnimSet(ActorBody* body, const BanjoactorBodyParams* params)
{
    if (params->hidingModelValue < 0)
        return;
    Entity* const entity = body->entity;
    auto* const set = static_cast<BuddyCarryAnimSet*>(Mem_AllocZeroed(sizeof(BuddyCarryAnimSet)));
    body->buddy = set;
    set->hideValue = static_cast<uint8_t>(params->hidingModelValue);
    set->carryHideValue = static_cast<uint8_t>(params->secondHidingModelValue);
    set->playedSet = kPlayUsual;
    const char* const suffix = Suffix(body);
    set->usualAnims[0].start = Entity_PickAnim(entity, params->startAnimName, suffix);
    set->usualAnims[0].loop = Entity_PickAnim(entity, params->holdAnimName, suffix);
    set->usualAnims[0].end = Entity_PickAnim(entity, params->endAnimName, suffix);
    set->usualIndex = 0;
    set->usualCount = 1;
    char name[kNameSize];
    for (int32_t i = 1; i < 3; ++i)
    {
        String_Printf(name, sizeof(name), "%d", i);
        const EntityAnimEntry* const start = Entity_PickAnim(entity, params->startAnimName, name);
        const EntityAnimEntry* const hold = Entity_PickAnim(entity, params->holdAnimName, name);
        const EntityAnimEntry* const end = Entity_PickAnim(entity, params->endAnimName, name);
        if (!start || !hold || !end)
            break;
        set->usualAnims[set->usualCount++] = {start, hold, end};
    }
    set->secondEnd = Entity_PickAnim(entity, params->waterEndAnimName, suffix);
    set->secondStart = Entity_PickAnim(entity, params->waterStartAnimName, suffix);
    set->disabledStart = Entity_PickAnim(entity, params->startAnimName, "actiondisabled");
    set->carryStart = Entity_PickAnim(entity, params->startAnimName, "carry");
    set->carryLoop = Entity_PickAnim(entity, params->holdAnimName, "carry");
    set->carryEnd = Entity_PickAnim(entity, params->endAnimName, "carry");
    set->horizontalStart = Entity_PickAnim(entity, params->startAnimName, "carryhoriz");
    set->horizontalLoop = Entity_PickAnim(entity, params->holdAnimName, "carryhoriz");
    set->ledgeStart = Entity_PickAnim(entity, params->startAnimName, "carryledge");
    set->ledgeLoop = Entity_PickAnim(entity, params->holdAnimName, "carryledge");
    set->ledgeEnd = Entity_PickAnim(entity, params->endAnimName, "carryledge");
    set->swimLoop = Entity_PickAnim(entity, params->holdAnimName, "carryswimsurface");
    for (int32_t i = 1; i <= 5; ++i)
    {
        String_Printf(name, sizeof(name), "%s_%s_%d", params->holdAnimName, "carrywalk", i);
        set->walkLoops[i - 1] = Entity_PickAnim(entity, name, suffix);
        if (!set->walkLoops[i - 1])
            break;
        ++set->walkCount;
    }
    set->tightropeStart = Entity_PickAnim(entity, params->startAnimName, "tightrope");
    set->phase = kSetIdle;
    entity->onModelValue = banjoactorBody_OnModelValue;
}

// 0x823CC658
void banjoactorBody_StartBuddyAnim(ActorBody* body, BuddyCarryAnimSet* set)
{
    Entity* const entity = body->entity;
    bool played = false;
    if (set->wantedSet)
    {
        set->playedSet = set->wantedSet;
    }
    else if (set->dizzyAnimation[0])
    {
        set->playedSet = kPlayUsual;
        played = Entity_PlayAnimByName(entity, set->dizzyAnimation, Suffix(body)) != nullptr;
        set->dizzyAnimation[0] = 0;
    }
    else if (actorBody_HasAnyFlag(body, kCarryingFlags, 3))
    {
        set->playedSet = kPlayCarry;
    }
    else if (Flag(body, kActorBodyFlagIsWaterBased))
    {
        set->playedSet = kPlayWaterBased;
    }
    else
    {
        set->playedSet = Flag(body, kActorBodyFlagIsOnTightRope) ? kPlayTightRope : kPlayUsual;
    }

    switch (set->playedSet)
    {
    case kPlayUsual:
        if (!played)
        {
            const bool usual = Entity_IsGroupReleased(entity) || !set->disabledStart;
            Entity_PlayAnimEntry(entity, usual ? set->usualAnims[set->usualIndex].start : set->disabledStart);
        }
        break;
    case kPlayWaterBased:
        Entity_PlayAnimEntry(entity, set->secondStart);
        break;
    case kPlayCarry:
    {
        const int32_t kind = CarryKind(body);
        if (set->carryKind == kCarryWalking)
        {
            set->walkIndex = 0;
            set->wantedWalkIndex = 0;
        }
        const EntityAnimEntry* const starts[5] = {set->carryStart, set->horizontalStart, set->ledgeStart, set->horizontalStart, set->carryStart};
        Entity_PlayAnimEntry(entity, starts[kind]);
        set->carryKind = kind;
        break;
    }
    case kPlayTightRope:
        Entity_PlayAnimEntry(entity, set->tightropeStart);
        break;
    }
    set->phase = kSetStart;
}

// 0x823CC880
void banjoactorBody_LoopBuddyAnim(ActorBody* body, BuddyCarryAnimSet* set)
{
    if (set->playedSet == kPlayCarry)
        banjoactorBody_LoopBuddyCarryAnim(body, CarryKind(body));
    else
        Entity_PlayAnimEntry(body->entity, set->usualAnims[set->usualIndex].loop);
    set->phase = kSetHold;
}

// 0x823CC948
int32_t banjoactorBody_EndBuddyAnim(ActorBody* body, BuddyCarryAnimSet* set)
{
    const EntityAnimEntry* animation = set->usualAnims[set->usualIndex].end;
    if (set->playedSet == kPlayWaterBased)
        animation = set->secondEnd;
    else if (set->playedSet == kPlayCarry)
        animation = set->carryKind == kCarryLedge ? set->ledgeEnd : set->carryEnd;
    const int32_t result = Entity_PlayAnimEntry(body->entity, animation);
    set->phase = kSetEnd;
    return result;
}

// 0x823CC9D0
void banjoactorBody_OnModelValue(Entity* entity, uint8_t index, uint8_t, bool)
{
    ActorBody* const body = entity->body;
    const BuddyCarryAnimSet* const set = body->buddy;
    if (set && (index == set->hideValue || index == set->carryHideValue) && set->phase > kSetIdle)
        actorBody_StopBuddy(body);
}

// 0x823CCA30
void banjoactorBody_LoopBuddyCarryAnim(ActorBody* body, int32_t kind)
{
    BuddyCarryAnimSet* const set = body->buddy;
    if (kind == kCarryWalking)
        set->walkIndex = set->wantedWalkIndex;
    const EntityAnimEntry* const holds[5] = {set->carryLoop, set->horizontalLoop, set->ledgeLoop, set->swimLoop, set->walkLoops[set->walkIndex]};
    Entity_PlayAnimEntry(body->entity, holds[kind]);
    set->carryKind = kind;
}

// 0x822283D8
void banjoactorBody_UpdateBuddy(ActorBody* body)
{
    BuddyCarryAnimSet* const set = body->buddy;
    if (!set)
        return;
    Entity* const entity = body->entity;
    if (IsLocal(entity) || (g_isOnline && !UIManager_Get()->isInLobby))
    {
        const bool can = Entity_IsGroupReleased(entity) || Flag(body, kActorBodyFlagIsInVehicle);
        if (set->heldByFlags && can)
        {
            --set->holdCount;
            set->heldByFlags = 0;
        }
        else if (!set->heldByFlags && !can && actorBody_HasAnyFlag(body, kDialogOrStandingFlags, 2))
        {
            Hold(set, 0);
            set->heldByFlags = 1;
        }
    }

    const ActorWrenchCarry* const carry = body->capsule ? body->capsule->carry : nullptr;
    const bool holds = carry && carry->spring && !carry->letsGo && carry->heldBody;
    if (set->heldByObject && !holds)
    {
        --set->holdCount;
        set->heldByObject = 0;
    }
    else if (!set->heldByObject && holds)
    {
        Hold(set, 1);
        set->heldByObject = 1;
    }

    switch (set->phase)
    {
    case kSetIdle:
        if (set->holdCount)
        {
            set->isHidden = 1;
            if (set->hidesForCarry)
                set->isCarryHidden = 1;
            banjoactorBody_StartBuddyAnim(body, set);
        }
        break;
    case kSetStart:
    {
        const int32_t slot = set->usualAnims[0].start->slot;
        if (SlotOver(entity, slot))
        {
            if (set->fadesAfterStart)
            {
                Avatar_FadeOutAnimLayer(entity, slot, kFadeTime, 1);
                set->phase = kSetHold;
            }
            else
            {
                banjoactorBody_LoopBuddyAnim(body, set);
            }
        }
        PutModelValues(entity, set);
        break;
    }
    case kSetHold:
        StepHold(body, set);
        break;
    case kSetEnd:
        if (SlotOver(entity, set->usualAnims[0].end->slot))
        {
            set->phase = kSetIdle;
            set->usualIndex = 0;
            set->isHidden = 0;
            set->isCarryHidden = 0;
            PutModelValues(entity, set);
        }
        break;
    }
}
