#include "game/state_common.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

#include "core/array.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/actor_body.h"
#include "game/actor_body_carry.h"
#include "game/actor_body_events.h"
#include "game/actor_body_physics.h"
#include "game/actor_body_reach.h"
#include "game/actor_drone.h"
#include "game/actor_mind.h"
#include "game/anim_clip.h"
#include "game/anim_layers.h"
#include "game/anim_player.h"
#include "game/animation.h"
#include "game/avatar_callouts.h"
#include "game/banjoactor_ride.h"
#include "game/banjoactor_ride.h"
#include "game/challenges.h"
#include "game/collision_info.h"
#include "game/engine.h"
#include "game/entity_math.h"
#include "game/entity_mind_player.h"
#include "game/hud_indicators.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/multiplayer.h"
#include "game/object_grid.h"
#include "game/player_camera.h"
#include "game/player_stats.h"
#include "game/profiles.h"
#include "game/render_spatial.h"
#include "game/rope_ends.h"
#include "game/script_conditions.h"
#include "game/select_effect.h"
#include "game/state_hurt.h"
#include "game/state_ledge.h"
#include "game/ui.h"
#include "game/vehicle_block.h"
#include "game/vehicle_spawn.h"
#include "game/vehicle_status.h"
#include "game/world_part_fe8.h"
#include "game/world_query.h"
#include "scripting/scripts.h"

using namespace actor_state;

extern ParticleSpawnParams g_attachedFxSpawnParams; // avatar_callouts.cpp

namespace
{
constexpr uint8_t kRootTranslates = 0x70; // RootTransform::flags
constexpr float kPressStillCounts = 0.15000001f;
constexpr float kHeldLong = 0.30000001f;
constexpr int32_t kStateClimbPole = 19;
constexpr int32_t kStateLedgeGrab = 92;
constexpr int32_t kCalloutIntoWater = 263;

// The first entry of a state's record is what it changes to.
bool ChangeTo(ActorState* state, int32_t next)
{
    state->nextState = next;
    return true;
}

bool Steerable(const EntityAC8* body)
{
    return !body->noInputThisStep && !body->noInputCount && body->noInputTime <= 0.0f;
}

// The entity what it stands on belongs to, or null.
const Entity* GroundEntity(const EntityAC8* body)
{
    const CastHit& ground = body->contacts[0];
    return ground.isHit ? static_cast<const Entity*>(ground.entity) : nullptr;
}

uint32_t HighestBit(uint32_t value)
{
    return 31u - static_cast<uint32_t>(std::countl_zero(value));
}

Vec4 Subtract(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

int32_t SeatState(const StateInteractions* record, int32_t way)
{
    if (way == 4)
        return record->gunnerState;
    return way == 16 ? record->grenadeState : record->seatState;
}

const Entity* SeatOccupant(const Entity_C40* seat, uint16_t place)
{
    const Entity* const occupants[] = {seat->firstRider, seat->secondRider, seat->thirdRider};
    return place < 3 ? occupants[place] : nullptr;
}

// objMsgId_Actor_Dying.
struct ActorDyingMessage : WorldMessage
{
    Entity* entity;   // 0x04, who
    Entity* attacker; // 0x08, its body's blamedEntity
};

// objMsgId 222.
struct Message222 : WorldMessage
{
    int32_t isCarried; // 0x04, set for the entity that's taken, clear for the one let go
};

// Has the outline go round nothing but what's set after this.
void ClearOutline(SelectEffect* outline)
{
    outline->outlinesBlocks = 0;
    outline->outlinedEntity = nullptr;
    outline->outlinedVehicle = nullptr;
    outline->outlinedAttachment = nullptr;
    outline->bodyModel = nullptr;
    outline->outlinedBody.entity = nullptr;
    outline->outlinedBody.body = nullptr;
}

void ShowOutline(SelectEffect* outline, uint32_t slot)
{
    (slot ? outline->isShownSecond : outline->isShown) = 1;
    outline->outlineViewport = static_cast<int32_t>(slot);
}
} // namespace

namespace actor_state
{
int32_t StateByName(const char* name)
{
    return WorldChallenges_FindSortedName(161, kActorBodyStateNames + 1, name) + 1;
}

int32_t FlagByName(const char* name)
{
    return WorldChallenges_FindSortedName(kActorBodyFlagNames, kActorBodyFlagNameTable, name) + 1;
}

void PushAcceleration(EntityAC8* body, float scale)
{
    body->velocityGainBefore = body->velocityGain;
    body->maxAccelerationBefore = body->maxAcceleration;
    body->velocityGain *= scale;
    body->maxAcceleration = 500.0f;
    ++body->accelerationPushCount;
}

void PopAcceleration(EntityAC8* body)
{
    --body->accelerationPushCount;
    body->maxAcceleration = body->maxAccelerationBefore;
    body->velocityGain = body->velocityGainBefore;
}

void PushTurnRecords(EntityAC8* body)
{
    for (int i = 0; i < 6; i += 2)
        std::memcpy(body->turnRecords[i + 1], body->turnRecords[i], sizeof(body->turnRecords[i]));
    ++body->turnRecordIndex;
}

void PopTurnRecords(EntityAC8* body)
{
    --body->turnRecordIndex;
}

void PutStepAssist(EntityAC8* body, bool anyMode)
{
    const Entity* const entity = body->entity;
    const bool on = (anyMode || body->bodyMode == 2) && (Common_util_82206CB0(entity) ||
                                          Flag(entity->body, kActorBodyFlagForceStepAssist));
    if (!body->capsule)
        return;
    if (on)
        body->capsule->flags |= 0x80u;
    else
        body->capsule->flags &= ~0x80u;
}

void ClearStepAssist(EntityAC8* body)
{
    if (body->capsule)
        body->capsule->flags &= ~0x80u;
}

void WatchWater(EntityAC8* body)
{
    ++body->waterWatchCount;
}

void UnwatchWater(EntityAC8* body)
{
    --body->waterWatchCount;
    if (body->checksDeepWater || body->waterWatchCount)
        return;
    body->isUnderwater = 0;
    CastHit& water = body->contacts[2];
    water.isHit = 0;
    water.entity = nullptr;
    water.contactFlags = 0;
    water.body = nullptr;
    water.part = 0;
}

bool LifeSpent(const EntityAC8* body)
{
    return !body->regeneratesHealth && body->health == 0.0f && body->maxHealth != 0.0f;
}

void HoldCounters(EntityAC8* body)
{
    if (!body->holdsCounters)
    {
        Common_util_8227B178(body, 63);
        body->holdsCounters = 1;
    }
    body->counterHoldTimeLeft = body->counterHoldTime;
    ++body->counterHoldCount;
}

void ClearCenterOfMassShift(Entity* entity)
{
    if (entity->shiftsCenterOfMass)
    {
        entity->shiftsCenterOfMass = 0;
        entity->takesCenterOfMass = 1;
    }
}

void SetCenterOfMassShift(Entity* entity, const Vec4& shift)
{
    entity->centerOfMassShift = shift;
    entity->shiftsCenterOfMass = 1;
    entity->takesCenterOfMass = 1;
}

void HoldRotation(EntityAC8* body, const Vec4& rotation)
{
    EntityAC8_704* const mover = body->mover;
    mover->goalRotation = rotation;
    mover->hasGoalRotation = 1;
    mover->usesSphere = 1;
    mover->sphereUseChanged = 1;
}

void ReleaseRotation(EntityAC8* body)
{
    EntityAC8_704* const mover = body->mover;
    mover->hasGoalPosition = 0;
    mover->hasGoalRotation = 0;
    mover->sphereUseChanged = 1;
    mover->usesSphere = 0;
}

bool QuietCollisions(EntityAC8* body)
{
    for (const uint32_t flag : {kActorBodyFlagIsBeingHit, kActorBodyFlagIsInKnockDown, kActorBodyFlagIsInContainer,
                                kActorBodyFlagUnderSuckUpControl, kActorBodyFlagIsFrozen, kActorBodyFlagIsDizzy,
                                kActorBodyFlagIsBeingZapped})
    {
        if (Flag(body, flag))
            return false;
    }
    Entity* const entity = body->entity;
    if (entity->isHeld)
        return false;
    ++entity->collisionInfo.sounds.unk50;
    ++entity->collisionInfo.effects.holdCount;
    return true;
}

void RestoreCollisions(EntityAC8* body)
{
    --body->entity->collisionInfo.sounds.unk50;
    --body->entity->collisionInfo.effects.holdCount;
}

void HoldCarried(EntityAC8* body)
{
    EntityAC8_800* const held = body->buddy;
    if (!held)
        return;
    if (!held->holdCount)
        held->hidesForCarry = 0;
    ++held->holdCount;
    held->fadesAfterStart = 1;
}

void ReleaseCarried(EntityAC8* body)
{
    if (body->buddy)
        --body->buddy->holdCount;
}

bool IsOthersCarry(const EntityAC8* body, const void* message)
{
    const auto* const own = static_cast<const StateCarryMessage*>(message);
    return own->type == kMsgAvatarCarryActionAdded && own->entity != body->entity;
}

void PlaceAt(Entity* entity, const Vec4& position)
{
    if (Common_util_82217A50(entity))
    {
        const Matrix44& inverse = entity->attachment->inverseParentFrame;
        const auto along = [&](float x, float y, float z, float w)
        { return position.x * x + position.y * y + position.z * z + w; };
        entity->translation = Vec4{along(inverse.r[0].x, inverse.r[1].x, inverse.r[2].x, inverse.r[3].x),
                             along(inverse.r[0].y, inverse.r[1].y, inverse.r[2].y, inverse.r[3].y),
                             along(inverse.r[0].z, inverse.r[1].z, inverse.r[2].z, inverse.r[3].z),
                             along(inverse.r[0].w, inverse.r[1].w, inverse.r[2].w, inverse.r[3].w)};
    }
    else
    {
        entity->translation = position;
    }
    entity->hasTransform = 0;
    entity->wantedPosition = entity->translation;
    Common_util_82217AC8(entity);
}

int32_t ClassState28(EntityAC8* body)
{
    return static_cast<const ActorBodyClass*>(body->objectClass)->getStandState(body);
}

int32_t ClassState2C(EntityAC8* body)
{
    return static_cast<const ActorBodyClass*>(body->objectClass)->getWalkState(body);
}

bool IsLocal(const Entity* entity)
{
    return entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0;
}

float Random()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
}

void Send(Entity* entity, void* message)
{
    entity->objectClass->handleMessage(reinterpret_cast<Object*>(entity), message);
}

const Animation* PrimaryAnimation(const Entity* entity)
{
    return entity->animSlots ? entity->animSlots->slots[0]->animation : nullptr;
}

bool PrimaryCrossed(const Entity* entity, float time)
{
    return entity->animSlots && EntityAnimSlots_LayerCrossedTime(entity->animSlots, 0, time);
}

int32_t CountEvent1(const void* message, int32_t count)
{
    const auto* const own = static_cast<const StateAnimationEventMessage*>(message);
    if (own->event->type != 1)
        return count;
    return own->phase == 0 ? count + 1 : count - 1;
}
} // namespace actor_state

// 0x821F2E00
bool Common_util_821F2E00(ActorState* state, const WorldPad* pad, const StateFlagButtons* record)
{
    if (!record->buttons || !record->state)
        return false;
    EntityAC8* const body = state->body;
    if (record->blockingFlag && Flag(body, record->blockingFlag))
        return false;
    if (!(Pressed(pad, body->entity) & record->buttons))
        return false;
    banjoactor_util_8253D990(body, 0);
    return ChangeTo(state, record->state);
}

// 0x821F2EC0
bool Common_util_821F2EC0(ActorState* state, const WorldPad* pad, const StateButtons* record, int32_t worksOffFloor,
                          int32_t blockedBySliding)
{
    if (!record->state)
        return false;
    EntityAC8* const body = state->body;
    Entity* const entity = body->entity;
    bool onFloor = Flag(body, kActorBodyFlagIsOnTheFloor);
    if (!worksOffFloor && !onFloor)
    {
        if (!body->capsule)
            return false;
        onFloor = true;
    }
    if (onFloor)
    {
        if (blockedBySliding && (Flag(body, kActorBodyFlagIsSliding) || body->slideAmount == 0.5f))
            return false;
    }
    else if (!worksOffFloor)
    {
        return false;
    }

    if (!(Pressed(pad, entity) & record->buttons))
    {
        if (!Steerable(body))
            return false;
        const uint32_t buttons = record->buttons & ~entity->blockedButtons;
        bool recent = false;
        for (uint32_t i = 0; i < 32 && !recent; ++i)
            recent = (buttons & (1u << i)) && entity->buttonTimes[i] <= kPressStillCounts;
        if (!recent)
            return false;
    }
    for (uint32_t i = 0; i < 32; ++i)
    {
        if (record->buttons & (1u << i))
            entity->buttonTimes[i] = 5.0f;
    }
    return ChangeTo(state, record->state);
}

// 0x821F3030. An entity of type 385 it touches makes it, unless a contact with flag 4 is what it is.
bool Common_util_821F3030(ActorState* state, const int32_t* next)
{
    Entity* const entity = state->body->entity;
    if (entity->isHeld || !*next || entity->tag != 1)
        return false;
    if ((!entity->holdsTarget || entity->stopsActuator) && !entity->hasNewTarget)
        return false;
    const InlineArray& contacts = entity->collisionInfo.records;
    for (auto* contact = InlineArray_Begin<CollisionContactRecord>(contacts);
         contact != InlineArray_End<CollisionContactRecord>(contacts); ++contact)
    {
        const auto* const other = static_cast<const Entity*>(contact->otherEntity);
        if ((contact->flags & 4) || !other || other->tag != 385)
            continue;
        entity->hasNewTarget = 0;
        entity->holdsTarget = 0;
        entity->stopsActuator = 1;
        return ChangeTo(state, *next);
    }
    return false;
}

// 0x821F3118
bool Common_util_821F3118(ActorState* state, const int32_t* next, int32_t noStick)
{
    if (!*next)
        return false;
    const EntityAC8* const body = state->body;
    const bool steepest = body->slideAmount == 0.5f;
    if (!Flag(body, kActorBodyFlagIsSliding) && !steepest)
        return false;
    if (!Common_util_822012A8(body->entity))
        return false;
    if (!noStick && body->slideTime < 0.2f && !steepest)
        return false;
    return ChangeTo(state, *next);
}

// 0x821F31D0
bool Common_util_821F31D0(ActorState* state, const StateCallout* record)
{
    if (!record->state)
        return false;
    EntityAC8* const body = state->body;
    if (!body->isUnderwater || Flag(body, kActorBodyFlagSupressWater))
        return false;
    if (record->callout)
        entityStateJump_util_82540AA8(body, record->callout, record->height);
    body->slideRestarted = 1;
    body->slideAmount = 0.0f;
    Common_util_823CE4F8(body);
    return ChangeTo(state, record->state);
}

// 0x821F3260
bool Common_util_821F3260(ActorState* state, const WorldPad* pad, const StateButtons* record, int32_t* found)
{
    if (!record->state)
        return false;
    EntityAC8* const body = state->body;
    Entity* const entity = body->entity;
    if (body->buddy && body->buddy->phase > 1)
        return false;
    if (!entity->talkTarget || entity->talkTarget != entity->standingTalkTarget)
        return false;
    *found = 1;
    Common_util_823D06F8(entity, 110, static_cast<Object*>(entity->talkTarget), nullptr, 0);
    if (!(Pressed(pad, entity) & record->buttons))
        return false;
    return ChangeTo(state, record->state);
}

// 0x8253DAD8
void Common_util_helper_8253DAD8(Entity* entity, void* body, Entity* other, bool vehicle, bool rope, bool model)
{
    SelectEffect* const outline = entity->outline;
    if (!outline || !Common_util_82206CB0(entity))
        return;
    const uint32_t slot = Player_SlotFromController(entity->player);
    if (vehicle)
    {
        outline->secondVehicle = other;
        ShowOutline(outline, slot);
        return;
    }
    if (other->unk1B6[0])
    {
        WorldMessageFindJoint find{};
        WorldMessage_Init(&find, kObjMsgBanjoAvatarGrabFindJointToCarry);
        find.body = body;
        Send(other, &find);
        ClearOutline(outline);
        outline->outlinedBody.bodyEntry = nullptr;
        outline->outlinedBody.entity = other;
        outline->outlinedBody.body = body;
        outline->outlinedBody.bone = find.bone;
        ShowOutline(outline, slot);
        return;
    }

    Entity_758* part = other->movingParts;
    while (part < other->movingPartsEnd && part->body != body)
        ++part;
    if (part < other->movingPartsEnd)
    {
        if (part->entity == outline->world->background && !part->attachment)
            return;
        ClearOutline(outline);
        outline->outlinedBody.bodyEntry = part;
    }
    else if (rope)
    {
        outline->modelBody = body;
        outline->bodyModel = reinterpret_cast<ModelInstance*>(other->model);
    }
    else if (model)
    {
        WorldMessageFindModel find{};
        WorldMessage_Init(&find, kObjMsgBanjoAvatarGrabFindModelToCarry);
        find.body = body;
        Send(other, &find);
        outline->modelBody = body;
        outline->bodyModel = find.model;
    }
    else
    {
        ClearOutline(outline);
        outline->outlinedBody.bodyEntry = nullptr;
        outline->outlinedEntity = other;
    }
    ShowOutline(outline, slot);
}

// 0x821F36B8
bool Common_util_helper_821F36B8(Entity* entity, ActorState* state, const WorldPad* pad, StateInteractions* record)
{
    constexpr uint32_t kPreviousButton = 0x100;
    constexpr uint32_t kNextButton = 0x200;
    if (!record->carryButtons || !IsLocal(entity))
        return false;
    EntityAC8* const body = entity->body;
    if (Sample(pad).pressed & kPreviousButton)
        entity->pickStep = -1;
    if (Sample(pad).pressed & kNextButton)
        entity->pickStep = 1;

    const EntityAC8_6F8_180* const carry = body->capsule->carry;
    if (carry && carry->spring && !carry->letsGo && carry->heldBody)
    {
        if (Sample(pad).buttons & record->carryButtons)
            return false;
        banjoactor_util_8253D990(body, 0);
        return true;
    }

    ActorReachRecord found;
    if (!banjoactor_util_823CEEA8(entity, &found))
        return false;
    if (found.flags & kActorReachHidden)
    {
        SelectEffect* const outline = entity->outline;
        if (outline && Common_util_82206CB0(entity))
        {
            outline->secondVehicle = found.entity;
            ShowOutline(outline, Player_SlotFromController(entity->player));
        }
        return false;
    }
    if (Steerable(body) && Common_util_822012A8(entity))
        Common_util_helper_8253DAD8(entity, found.body, found.entity, (found.flags & kActorReachVehicle) != 0,
                                    (found.flags & kActorReach1000) != 0, (found.flags & kActorReach4000) != 0);
    if (!(Pressed(pad, state->body->entity) & record->carryButtons))
        return false;
    body->pickUpEntity = found.entity;
    body->pickUpBody = found.body;
    return true;
}

// 0x821F3368
bool Common_util_821F3368(Entity* entity, ActorState* state, const WorldPad* pad, StateInteractions* record)
{
    if (Common_util_helper_821F36B8(entity, state, pad, record))
        return true;
    if (Character_util_8253FDE0(entity, 1))
    {
        Entity_C40* const seat = entity->boardingSeat;
        if (seat && entity->boardingVehicle && !SeatOccupant(seat, entity->boardingPlace))
        {
            const int32_t way = Common_util_82617388(seat);
            if (SeatState(record, way) && banjoactor_util_82541310(entity->boardingVehicle, entity, seat, nullptr, 0))
            {
                alignas(16) uint8_t message[0x40] = {};
                WorldMessage_Init(message, kMsgBanjoActorVehicleSeatChecking);
                Send(entity, message);
                const int32_t next = SeatState(record, way);
                EntityAC8* const body = state->body;
                if (next && (Pressed(pad, body->entity) & record->seatButtons))
                {
                    banjoactor_util_8253D990(body, 0);
                    return ChangeTo(state, next);
                }
            }
        }
        WorldLevel* const level = entity->world->level;
        if (!record->seatHoldState || seat || entity->carriedBody || entity->body->slideAmount > 0.0f || g_isOnline ||
            !(Sample(pad).buttons & record->seatButtons))
        {
            record->seatHoldTime = 0.0f;
        }
        else
        {
            record->seatHoldTime += entity->frameTime;
            if (record->seatHoldTime >= 0.5f)
            {
                if (!level->gameId)
                    return ChangeTo(state, record->seatHoldState);
                if (Common_util_82206CB0(entity) && entity->noChangeDialogId && !Common_util_821B4678(level->dialogQueue))
                {
                    Common_util_823F0890(level->dialogQueue, &entity->noChangeDialogId, nullptr, entity->player, "", 1, nullptr, 0,
                                         nullptr, 0, 0, 0, 0);
                    record->seatHoldTime = 0.0f;
                }
            }
        }
    }

    if (!record->flipButton || !Character_util_8253FDE0(entity, 0))
        return false;
    const uint32_t button = HighestBit(record->flipButton);
    const float held = pad->state.heldTimes[button];
    const float before = pad->state.previousHeldTimes[button];
    if (before >= kHeldLong)
        return false;
    if (held >= kHeldLong)
        record->flipWasHeld = 1;
    else if (Sample(pad).released & record->flipButton)
        record->flipWasHeld = 0;
    else
        return false;
    record->flipTriggered = 1;
    return false;
}

// 0x82540040
bool Common_util_82540040(ActorState* state, const WorldPad* pad, const StateButtons* record)
{
    if (!record->state)
        return false;
    EntityAC8* const body = state->body;
    Entity* const entity = body->entity;
    if (Flag(body, kActorBodyFlagSupressWater) || !body->contacts[2].isHit)
        return false;
    if (body->floatDepth + entity->position.y + 0.5f < body->contacts[2].position.y)
        return false;
    if (!Common_util_821F2EC0(state, pad, record, 1, 1))
        return false;
    Common_util_helper_82540BA0(entity, body);
    return true;
}

// 0x82540100
bool Common_util_82540100(ActorState* state, const int32_t* next)
{
    if (next && !*next)
        return false;
    EntityAC8* const body = state->body;
    Entity* const entity = body->entity;
    if (body->abilityDelays[3] > 0.0f || !Common_util_82206CB0(entity) || entity->velocity.y >= 0.0f)
        return false;
    const float up = entity->modelScale * body->height * entity->scaleY * 0.25f;
    const float radius = entity->modelScale * body->radius * entity->scaleZ * 1.75f;
    Vec4 point = entity->position;
    point.y += up;
    float height;
    void* const pole = entityMindPlayer_util_821EE958(entity->world->level, &point, radius, &height);
    if (!pole)
        return false;
    body->climbPole = pole;
    body->climbPoleHeight = height;
    body->climbPoleReachUp = up;
    return ChangeTo(state, kStateClimbPole);
}

// 0x82540248
bool Common_util_82540248(ActorState* state, const StateOffFloor* record)
{
    EntityAC8* const body = state->body;
    const bool inWater = body->isUnderwater && !Flag(body, kActorBodyFlagSupressWater);
    bool onFloor = Flag(body, kActorBodyFlagIsOnTheFloor);
    const Entity* const ground = onFloor ? GroundEntity(body) : nullptr;
    if (ground)
    {
        if (record->ignoresMovable && ground->mass > 0.0f)
            onFloor = false;
        if (onFloor && record->ignoresTarget)
        {
            const Entity_AC4* const mind = body->entity->mind;
            const TargetBox* const target = mind ? mind->target : nullptr;
            if (target && target->entity == ground)
                onFloor = false;
        }
    }
    if (inWater || (!onFloor && (!Flag(body, kActorBodyFlagIsWaterBased) || body->contacts[2].isHit)))
        return false;
    body->isUnderwater = 0;
    return ChangeTo(state, record->state);
}

// 0x82540360
bool Common_util_82540360(ActorState* state, const int32_t* next)
{
    if (!*next || !Flag(state->body, kActorBodyFlagIsAtWaterTop))
        return false;
    Common_util_82223698(state->body->entity, 240, nullptr);
    return ChangeTo(state, *next);
}

// 0x825403D8
bool Common_util_825403D8(ActorState* state, const WorldPad* pad, const StateButtons* record)
{
    if (!record->state)
        return false;
    const EntityAC8* const body = state->body;
    const CastHit& hit = body->contacts[3];
    if (!(hit.isHit && (hit.contactFlags & 1)) && !(Pressed(pad, body->entity) & record->buttons))
        return false;
    return ChangeTo(state, record->state);
}

// 0x825405F8
bool Common_util_825405F8(ActorState* state)
{
    EntityAC8* const body = state->body;
    if (body->entity->velocity.y >= 0.0f)
        return false;
    void* ledge;
    Vec4 a, b, c;
    if (!Common_util_helper_8253E720(body->entity, &ledge, &a, &b, &c))
        return false;
    if (Common_util_82540100(state, nullptr))
        return true;
    body->ledgeBody = ledge;
    body->ledgeFound = 1;
    body->ledgePoint = a;
    body->ledgeNormal = b;
    body->ledgeEdge = c;
    return ChangeTo(state, kStateLedgeGrab);
}

// 0x825406E0
bool Common_util_825406E0(ActorState* state, const StateInteractions* record, uint8_t held)
{
    const EntityAC8* const body = state->body;
    EntityAC8_6F8_180* const carried = body->capsule ? body->capsule->carry : nullptr;
    if (carried && carried->spring && !carried->letsGo)
    {
        carried->unk3D = held;
        carried->flipStepsLeft = 1;
        return false;
    }
    if (!record->flipState || !entityStateFlip_util(body->entity, 1.3f, 0.85f, 1.0f, 1))
        return false;
    return ChangeTo(state, record->flipState);
}

bool StepFlip(ActorState* state, StateInteractions* record)
{
    if (!record->flipTriggered)
        return false;
    const int32_t held = record->flipWasHeld;
    record->flipTriggered = 0;
    record->flipWasHeld = 0;
    return Common_util_825406E0(state, record, static_cast<uint8_t>(held));
}

// 0x825407A0
bool Common_util_825407A0(const ActorState* state, int32_t countsPushes)
{
    const EntityAC8* const body = state->body;
    if (!Flag(body, kActorBodyFlagIsContactingWall))
        return false;
    const float x = body->targetVelocity[0];
    const float z = body->targetVelocity[2];
    if (x == 0.0f && z == 0.0f)
    {
        const EntityAC8_6F8* const physics = body->capsule;
        if (!countsPushes || !physics)
            return false;
        const Vec4& pushed = physics->decayingPush;
        return Length3(physics->stepPush) > 0.36f ||
               pushed.x * pushed.x + pushed.y * pushed.y + pushed.z * pushed.z > 0.36f;
    }
    if (body->contacts[1].surfaceFlags & 0x100010)
        return false;
    const Vec4 wall = Vec3_Normalize(Vec4{body->contacts[1].normal.x, 0.0f, body->contacts[1].normal.z, 0.0f});
    const Vec4 direction = Vec3_Normalize(Vec4{x, 0.0f, z, 0.0f});
    return wall.x * direction.x + wall.z * direction.z < -0.7f && body->slideAmount <= 0.0f;
}

// 0x8253FE40
void Common_util_8253FE40(StateFlagButtons* record, const StateFlagButtonsParams* params)
{
    record->buttons = params->buttons;
    record->state = StateByName(params->state);
    record->blockingFlag = FlagByName(params->blockingFlag);
}

// 0x8253FED8
void Common_util_8253FED8(StateCallout* record, const StateCalloutParams* params)
{
    record->state = StateByName(params->state);
    record->callout = Common_util_82223760(params->callout);
    record->height = params->height;
}

// 0x821D3438
void Common_util_821D3438(StateInteractions* record, const StateInteractionsParams* params)
{
    record->seatButtons = params->seatButtons;
    record->seatState = StateByName(params->seatState);
    record->gunnerState = StateByName(params->gunnerState);
    record->grenadeState = record->gunnerState ? 37 : 0; // DriveVehicleGunnerGrenade
    record->seatHoldState = StateByName(params->seatHoldState);
    record->carryButtons = params->carryButtons;
    record->flipButton = params->flipButton;
    record->flipState = StateByName(params->flipState);
}

// 0x82540DF0
bool Common_util_82540DF0(StickSteering* out, const AssetId* asset)
{
    if (!*asset)
        return false;
    void* const data = Asset_Get(asset, 0);
    if (!data)
        return false;
    std::memcpy(out, data, sizeof(*out));
    Asset_Release(data);
    return true;
}

// 0x82540E68
float Common_util_82540E68(EntityAC8* body, const float* stick, const StickSteering* params)
{
    for (int32_t axis = 2; axis <= 4; axis += 2)
        std::memcpy(body->turnRecords[body->turnRecordIndex + axis], params->turnRecord, sizeof(params->turnRecord));
    float angles[3];
    Common_util_82218850(body->entity, angles);
    angles[2] = Math_Remap(stick[0], -1.0f, 1.0f, -params->leanAngle, params->leanAngle);
    angles[1] += Math_Remap(stick[0], -1.0f, 1.0f, params->turnAngle, -params->turnAngle);
    Common_util_822276F0(body->entity, angles);
    return angles[1];
}

// 0x82540F98
void Common_util_82540F98(EntityAC8* body, const float* stick, const StickSteering* params)
{
    float* const record = body->turnRecords[body->turnRecordIndex];
    record[0] = params->pitchMinStep;
    record[1] =
        Math_Remap(Length3(body->entity->velocity), params->slowSpeed, params->fastSpeed, params->slowPitchStep, params->fastPitchStep);
    record[2] = params->pitchGain;
    float angles[3];
    Common_util_82218850(body->entity, angles);
    angles[0] = stick[1] >= 0.0f ? Math_Remap(stick[1], 0.0f, 1.0f, 0.0f, params->pitchAngle)
                                 : Math_Remap(stick[1], -1.0f, 0.0f, -params->pitchAngle, 0.0f);
    Common_util_822276F0(body->entity, angles);
}

// 0x825410B0
void Common_util_825410B0(SteeredSpeed* out, const EntityAC8* body)
{
    out->deceleration = 5.0f;
    const float top = body->swimSpeed * body->carrySpeedScale * body->speedLimitScale * body->speedScale;
    out->speed = std::max(Length3(body->entity->velocity), top);
}

// 0x82541138
void Common_util_82541138(SteeredSpeed* speed, EntityAC8* body, const WorldPad* pad, uint32_t buttons)
{
    Entity* const entity = body->entity;
    const float top = body->swimSpeed * body->carrySpeedScale * body->speedLimitScale * body->speedScale;
    if (top > speed->speed && (Sample(pad).buttons & buttons))
        speed->speed = std::min(speed->speed + (top - speed->speed) * Frame_ShareOver(0.1f, entity->frameTime), top);
    float angles[3];
    Common_util_82217FD0(entity, angles);
    const Vec4 velocity = cameraModeGame_util_8221EEB8(Vec4{}, angles[0], angles[1], speed->speed);
    speed->speed = std::max(speed->speed - entity->frameTime * speed->deceleration, 0.0f);
    Actor_SetVelocity(body, &velocity, false);
    Vector3_Store(body->targetVelocity, velocity);
}

// 0x82230888
void Common_util_82230888(const Entity* entity, const WorldPad* pad, float* out, int32_t stick)
{
    out[0] = 0.0f;
    out[1] = 0.0f;
    if (entity->ignoresStick[stick])
        return;
    const PadSample& sample = Sample(pad);
    out[0] = stick ? sample.rightX : sample.leftX;
    out[1] = stick ? sample.rightY : sample.leftY;
}

// 0x82230748
void Common_util_82230748(const EntityAC8* body, const WorldPad* pad, float* angle, float* amount)
{
    *angle = 0.0f;
    *amount = 0.0f;
    if (!pad || !Steerable(body))
        return;
    float stick[2];
    Common_util_82230888(body->entity, pad, stick, 0);
    *amount = std::min(1.0f, std::sqrt(stick[0] * stick[0] + stick[1] * stick[1]));
    if (stick[0] != 0.0f || stick[1] != 0.0f)
        *angle = Math_Atan2(stick[1], stick[0]);
}

// 0x82230808
void Common_util_82230808(EntityAC8* body, const WorldPad* pad, float maxAmount, int32_t slope, int32_t alongWall,
                          int32_t velocity, int32_t pitch, float facing, int32_t useFacing)
{
    float angle;
    float amount;
    Common_util_82230748(body, pad, &angle, &amount);
    entityStateJump_util(body, amount, angle, maxAmount, facing, slope, alongWall, velocity, pitch, useFacing);
}

// 0x8222E370. While its camera holds the view it faces the camera's way at once.
float Common_util_8222E370(EntityAC8* body, Entity* entity, const WorldPad* pad, int32_t slope, float* angle)
{
    if (body->physicsKind == 1)
    {
        Common_util_822302C8(body);
        return 0.0f;
    }
    float angles[3] = {0.0f, 0.0f, 0.0f};
    PlayerCamera* const camera = entity->camera;
    if (camera && ((camera->frameFlags & 0x100) || camera->distance == 2))
    {
        *angle = Common_util_82233DE8(camera) + kPi;
        angles[1] = *angle;
        Common_util_82224670(entity, angles, 0);
        Common_util_822145F8(body);
        camera->modeView.extraAngles[1] = 0.0f;
        return 0.0f;
    }

    float stickAngle;
    float amount;
    Common_util_82230748(body, pad, &stickAngle, &amount);
    angles[1] = *angle;
    bool turned = false;
    if (amount > 0.050000001f)
    {
        turned = true;
        angles[1] = stickAngle;
    }
    if (Flag(body, kActorBodyFlagIsEditingVehicle) && body->entity->targetVehicle)
    {
        Vector3_ToYaw(&angles[1], Subtract(body->entity->targetVehicle->position, entity->position));
        turned = true;
    }
    Common_util_822276F0(body->entity, angles);
    if (turned)
        *angle = angles[1];
    if (slope)
        Common_util_821E3CC0(body);
    Common_util_82217FD0(entity, angles);
    const float turns = (angles[1] - *angle) * 0.15915494f;
    return static_cast<float>((turns - std::nearbyint(turns)) * 6.283185482025146);
}

// 0x8227C5C0
void Common_util_8227C5C0(EntityAC8* body, float scale)
{
    for (int32_t axis = 0; axis < 6; axis += 2)
    {
        for (float& value : body->turnRecords[body->turnRecordIndex + axis])
            value *= scale;
    }
}

// 0x823A28E0
void Common_util_823A28E0(EntityAC8* body, const Vec4* point)
{
    if (!Steerable(body))
        return;
    float angles[3] = {0.0f, 0.0f, 0.0f};
    Vector3_ToYaw(&angles[1], Subtract(*point, body->entity->position));
    Common_util_822276F0(body->entity, angles);
}

// 0x8227ACE8
void Common_util_8227ACE8(EntityAC8* body)
{
    if (--body->noCollisionCount != 0)
        return;
    alignas(16) uint8_t message[0x40] = {};
    WorldMessage_Init(message, kObjMsgActorPushOut);
    body->objectClass->handleMessage(body, message);
}

// 0x822032A0
void entityStateJump_util(EntityAC8* body, float amount, float angle, float maxAmount, float facing, int32_t slope,
                          int32_t alongWall, int32_t velocity, int32_t pitch, int32_t useFacing)
{
    Entity* const entity = body->entity;
    amount = std::min(amount, maxAmount);
    if (amount <= 0.1f)
    {
        if (slope)
            Common_util_821E3CC0(body);
        else
            Common_util_822302C8(body);
        Vector3_Zero(body->targetVelocity);
        return;
    }

    float angles[3] = {0.0f, angle, 0.0f};
    float yaw;
    if (alongWall && body->contacts[1].isHit && Vector3_ToYaw(&yaw, body->contacts[1].normal))
        angles[1] = yaw + kPi;
    Common_util_822276F0(entity, angles);
    if (slope)
        Common_util_821E3CC0(body);
    if (useFacing && amount > facing)
    {
        Common_util_82217FD0(entity, angles);
        angle = angles[1];
    }
    body->rootMotionAngles[1] = angle;
    Vec4 out;
    entityStateJump_util_helper(body, amount, TopSpeed(body), angle, &out, velocity, pitch);
    Vector3_Store(body->targetVelocity, out);
}

// 0x82203428
void entityStateJump_util_helper(EntityAC8* body, float amount, float speed, float angle, Vec4* out, int32_t velocity,
                                 int32_t pitch)
{
    Entity* const entity = body->entity;
    float pitchAngle = 0.0f;
    if (pitch && body->contacts[0].isHit && Common_util_822397B0(body, 0.5f))
    {
        float roll;
        entityStateTightRope_util(body->contacts[0].normal, angle, &pitchAngle, &roll);
    }
    body->rootMotionAngles[0] = pitchAngle;
    *out = cameraModeGame_util_8221EEB8(Vec4{}, pitchAngle, angle, entity->scaleZ * amount * speed);
    if (!velocity)
        return;
    const float current = LengthXZ(entity->velocity);
    if (!(current > 0.0f))
        return;
    Vec4 turned = Common_util_82208AE8(Vec4{}, angle, current);
    turned.y = entity->velocity.y;
    Actor_SetVelocity(body, &turned, false);
}

// 0x821F4308
void entityStateTightRope_util(const Vec4& normal, float angle, float* pitch, float* roll)
{
    *pitch = 0.0f;
    *roll = 0.0f;
    float slope;
    float yaw;
    if (!Vector3_ToPitchYaw(&slope, &yaw, normal))
        return;
    const float turns = (yaw - angle) * 0.15915494f;
    const float difference = (turns - std::nearbyint(turns)) * 6.2831855f;
    const float size = std::fabs(difference);
    const float tilt = slope + kHalfPi;
    *pitch = Math_Remap(size, 0.0f, kPi, tilt, -tilt);
    *roll = size < kHalfPi ? Math_Remap(size, 0.0f, kHalfPi, 0.0f, tilt) : Math_Remap(size, kHalfPi, kPi, tilt, 0.0f);
    if (difference > 0.0f)
        *roll = -*roll;
}

// 0x821E3CC0
void Common_util_821E3CC0(EntityAC8* body)
{
    Entity* const entity = body->entity;
    float angles[3];
    Common_util_82218850(entity, angles);
    angles[0] = 0.0f;
    angles[2] = 0.0f;
    if (body->contacts[0].isHit)
    {
        float facing[3];
        Common_util_82217FD0(entity, facing);
        entityStateTightRope_util(body->contacts[0].normal, facing[1], &angles[0], &angles[2]);
    }
    Common_util_822276F0(entity, angles);
}

// 0x822302C8
void Common_util_822302C8(EntityAC8* body)
{
    float angles[3];
    Common_util_82218850(body->entity, angles);
    angles[0] = 0.0f;
    angles[2] = 0.0f;
    Common_util_822276F0(body->entity, angles);
}

// 0x822145F8
void Common_util_822145F8(EntityAC8* body)
{
    float angles[3];
    QuaternionToAngles(body->entity->rotation, angles);
    Common_util_822276F0(body->entity, angles);
}

// 0x82218850
void Common_util_82218850(const Entity* entity, float* out)
{
    QuaternionToAngles(entity->wantedRotation, out);
}

// 0x821D7FF0. The turn that takes straight up to the ground's normal, after the yaw's.
Vec4 Common_util_821D7FF0(const EntityAC8* body, const Vec4* point)
{
    Entity* const entity = body->entity;
    const Entity_AC4* const mind = entity->mind;
    const TargetBox* const target = mind ? mind->target : nullptr;
    const Vec4 straightUp = {0.0f, 1.0f, 0.0f, 0.0f};
    Vec4 up = straightUp;
    if (Flag(body, kActorBodyFlagIsOnTheFloor) && body->contacts[0].isHit)
        up = body->contacts[0].normal;

    float angles[3] = {0.0f, 0.0f, 0.0f};
    if (point || target)
    {
        Vector3_ToYaw(&angles[1], Subtract(point ? *point : target->shape.base, entity->position));
    }
    else
    {
        float facing[3];
        Common_util_82217FD0(entity, facing);
        angles[1] = facing[1];
    }
    Vec4 tilt;
    Quaternion_FromTwoVectors(&tilt, straightUp, up);
    return Quat_Multiply(tilt, Quat_Normalize(Quat_FromEuler(angles)));
}

// 0x822397B0
bool Common_util_822397B0(const EntityAC8* body, float height)
{
    if (Flag(body, kActorBodyFlagIsOnTheFloor))
        return true;
    return body->contacts[0].isHit && body->entity->position.y - body->contacts[0].position.y < height;
}

// 0x821E8B38
bool Common_util_821E8B38(const EntityAC8* body, float scale)
{
    const Entity* const entity = body->entity;
    if (!entity->stepCount || Flag(body, kActorBodyFlagIsOnTheFloor))
        return false;
    if (body->capsule && !(body->capsule->flags & 2))
        return body->capsule->airTime >= 0.5f;
    const float height = entity->modelScale * body->height * entity->scaleY;
    const float drop = body->contacts[0].isHit ? entity->position.y - body->contacts[0].position.y : height * 2.0f;
    return drop > height * scale * 0.5f;
}

// 0x821EADA0
bool Common_util_helper_821EADA0(const Entity* entity, Vec4* out)
{
    if (!entity->animSlots)
        return false;
    const AnimSlot* const slot = entity->animSlots->slots[0];
    RootTransform* root;
    Pose_GetRootTransform(slot->pose, &root); // 0x82200378
    if (!(root->flags & kRootTranslates))
        return false;
    const float scale = entity->modelScale * entity->scaleZ;
    const float* const end = slot->animation ? slot->animation->clip.rootEndTranslation : nullptr;
    *out = end ? Vec4{end[0] * scale, end[1] * scale, end[2] * scale, 0.0f} : Vec4{};
    return true;
}

// 0x821EACB0
bool Common_util_821EACB0(const EntityAC8* body, float speed, float* out)
{
    Vec4 end;
    if (speed == 0.0f || !Common_util_helper_821EADA0(body->entity, &end))
        return false;
    const float distance = std::fabs(end.z);
    if (distance == 0.0f)
    {
        const Animation* const animation = PrimaryAnimation(body->entity);
        *out = animation ? entityStateDizzy_util(&animation->clip) : 0.0f;
    }
    else
    {
        *out = std::clamp(distance / speed, 0.1f, 50.0f);
    }
    return true;
}

// 0x82239EF0
float Actor_GetPrimaryAnimTime(const Entity* entity)
{
    const Animation* const animation = PrimaryAnimation(entity);
    return animation ? AnimPlayhead_GetTime_thisadj(&animation->clip) : 0.0f;
}

// 0x823CC4F0
void Common_util_823CC4F0(EntityAC8* body)
{
    EntityAC8_800* const held = body->buddy;
    if (!held || (held->holdCount && !Flag(body, kActorBodyFlagIsInDialog)))
        return;
    const EntityAnimEntry* const animation = held->usualAnims[0].end;
    held->phase = 1;
    held->usualIndex = 0;
    Avatar_ClearAnimLayer(body->entity, animation->slot);
    held->isHidden = 0;
    held->isCarryHidden = 0;
    Common_util_822B0CC0(body->entity, held->hideValue, 0, true);
    Common_util_822B0CC0(body->entity, held->carryHideValue, held->isCarryHidden, true);
}

// 0x823CC480
void Common_util_823CC480(EntityAC8* body)
{
    EntityAC8_800* const held = body->buddy;
    if (held && held->phase <= 1 && Common_util_822B0D58(body->entity, held->hideValue))
        banjoactorBody_util_823CC948(body, held);
}

// 0x8229B110
bool Avatar_IsBaseAnimFinished(const Entity* entity)
{
    const Animation* const animation = PrimaryAnimation(entity);
    if (animation && XuiAssetProtocol_GetTotalSize_thunk(&animation->clip) == 1)
        return Animation_IsFinished(animation);
    return PrimaryCrossed(entity, 1.0f);
}

// 0x8227B9C0
int32_t entityStateKnockDown_util(EntityAC8* body)
{
    if (body->dyingSent)
        return 0;
    Entity* const entity = body->entity;
    GameWorld* const world = entity->world;
    ActorDyingMessage message{};
    WorldMessage_Init(&message, kMsgActorDying);
    message.entity = entity;
    message.attacker = body->blamedEntity;
    for (WorldActorEntry* entry = world->actors; entry != world->actorsEnd; ++entry)
        Send(reinterpret_cast<Entity*>(entry->actor), &message);
    World_util_82394020(&world->scriptEvents, &message, nullptr, 0.0f, 0.0f);
    body->dyingSent = 1;
    return 1;
}

// 0x821DE6D8
bool Common_util_821DE6D8(const EntityAC8* body, const int32_t* flags, int32_t count)
{
    for (int32_t i = 0; i < count; ++i)
    {
        if (Flag(body, static_cast<uint32_t>(flags[i])))
            return true;
    }
    return false;
}

// 0x823CE4F8
void Common_util_823CE4F8(EntityAC8* body)
{
    body->speedLimitScale = Math_Remap(body->slideAmount, 0.0f, 0.5f, 1.0f, 0.25f);
    PutFlag(body, kActorBodyFlagIsSliding, body->slideAmount == 0.5f);
}

// 0x823D0A58
void entityMindPlayer_util_823D0A58(Entity* entity, void* held, Entity* object)
{
    Message222 message{};
    if (entity->carriedEntity)
    {
        WorldMessage_Init(&message, 222);
        message.isCarried = 0;
        Send(entity->carriedEntity, &message);
    }
    if (object)
    {
        WorldMessage_Init(&message, 222);
        message.isCarried = 1;
        Send(object, &message);
    }
    entity->carriedBody = held;
    entity->carriedEntity = object;
}

// 0x8253D990
void banjoactor_util_8253D990(EntityAC8* body, int32_t atOnce)
{
    if (!body->capsule)
        return;
    if (atOnce)
        Common_util_82343030(body->capsule);
    else if (body->capsule->carry)
        body->capsule->carry->letsGo = 1;
    entityMindPlayer_util_823D0A58(body->entity, nullptr, nullptr);
    body->pickUpBody = nullptr;
    body->pickUpEntity = nullptr;
    body->mayPickUp = 0;
    body->askedToPickUp = 0;
}

// 0x8253FDE0
bool Character_util_8253FDE0(const Entity* entity, int32_t index)
{
    if (g_isOnline || !entity->player)
        return true;
    static constexpr int32_t flags[] = {1696, 1698}; // 0x82100410, volatile flags
    const int32_t flag = flags[index];
    return (entity->player->flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
}

// 0x823D06F8
bool Common_util_823D06F8(Entity* entity, int32_t type, Object* object, const Vec4* position, int32_t shown)
{
    if (!Common_util_82206CB0(entity))
        return false;
    if (!entity->indicators)
        entity->indicators = HudIndicators_CreateSet(&entity->world->level->indicators, 0);
    HudIndicators_Add(entity->world, entity->indicators, entity->player, object, position, type, shown, 0, nullptr,
                      false);
    return true;
}

// 0x82540AA8
void entityStateJump_util_82540AA8(EntityAC8* body, int32_t callout, float offset)
{
    Entity* const entity = body->entity;
    const CastHit& water = body->contacts[2];
    Vec4 position = entity->position;
    if (!Flag(body, kActorBodyFlagSupressWater) && water.isHit)
        position.y = water.position.y;
    position.y += offset;
    ParticleSpawnParams& params = g_attachedFxSpawnParams;
    Vector3_Store(params.position, position);
    params.flags = 1;
    Common_util_82223698(entity, callout, &params);
    entityStateJump_util_825419E0(entity, 10, 20, true);
}

// 0x82540BA0
void Common_util_helper_82540BA0(Entity* entity, EntityAC8* body)
{
    constexpr int32_t kCalloutOutOfWater = 264;
    GameWorld* const world = entity->world;
    const CastHit& water = body->contacts[2];
    if (Flag(body, kActorBodyFlagSupressWater) || !water.isHit)
        return;
    const Vec4 position{entity->position.x, water.position.y, entity->position.z, 1.0f};
    ParticleSpawnParams& params = g_attachedFxSpawnParams;
    Vector3_Store(params.position, position);
    params.flags = 1;
    Common_util_82223698(entity, kCalloutOutOfWater, &params);
    entityStateJump_util_825419E0(body->entity, 7, 15, false);
    WorldPartFE8_Entry* const decals = FnTable821007C8_80_helper(world, 1);
    if (!decals)
        return;

    TargetShape shape;
    Common_util_82237268(entity, &shape);
    const float low = shape.radius * 3.0f;
    const float size = low + (shape.radius * 4.0f - low) * Random();
    const float lifetime = Random() + 2.0f;
    Matrix44 matrix = *Matrix4_GetIdentity();
    matrix.r[3] = position;
    FnTable821007C8_util_821CE068(decals, &matrix.r[0].x, size, 2.2f, size, 0.9f, world->clock.time, lifetime, 0.0f,
                                  0.5f, 1);
}

// 0x825419E0
void entityStateJump_util_825419E0(Entity* entity, int32_t min, int32_t max, bool large)
{
    GameWorld* const world = entity->world;
    const int32_t count = static_cast<int32_t>(static_cast<float>(max - min + 1) * Random() + static_cast<float>(min));
    const float radius = static_cast<float>(count) * 0.2f;
    WorldPartFE8_Entry* const decals = FnTable821007C8_80_helper(world, 1);
    Matrix44 matrix = *Matrix4_GetIdentity();
    const float y = entity->position.y + 1.8f;
    for (int32_t i = 0; i < count; ++i)
    {
        const float size = Random() * 1.5f + 0.5f;
        const float x = entity->position.x + Random() * (radius * 2.0f) - radius;
        const float z = entity->position.z + Random() * (radius * 2.0f) - radius;
        const float lifetime = Random() + 2.0f;
        const float time = Random() * 1.5f + world->clock.time;
        matrix.r[3] = Vec4{x, y, z, 1.0f};
        FnTable821007C8_util_821CE068(decals, &matrix.r[0].x, size, 2.0f, size, 0.6f, time, lifetime, 0.0f, 0.0f, 1);
    }
    if (large)
    {
        TargetShape shape;
        Common_util_82237268(entity, &shape);
        const float low = shape.radius * 3.0f;
        const float size = low + (shape.radius * 4.0f - low) * Random();
        const float lifetime = Random() + 2.0f;
        matrix.r[3] = Vec4{entity->position.x, y, entity->position.z, 1.0f};
        FnTable821007C8_util_821CE068(decals, &matrix.r[0].x, size, 2.2f, size, 0.9f, world->clock.time, lifetime,
                                      0.0f, 0.5f, 1);
    }
    if (!Common_util_82206CB0(entity))
        return;
    for (int32_t i = 0; i < count; ++i)
        Vehicle_util_82313A48(world->screenDroplets, 1.0f, 1.0f, Player_SlotFromController(entity->player));
}

// 0x82540958
void entityStateJump_util_82540958(EntityAC8* body, StateSplash* splash)
{
    if (!splash->watchesWater)
        return;
    const bool under = body->isUnderwater && !Flag(body, kActorBodyFlagSupressWater);
    if (splash->hasChecked && under && !splash->wasUnderWater)
        entityStateJump_util_82540AA8(body, kCalloutIntoWater, 0.0f);
    splash->wasUnderWater = under;
    splash->hasChecked = 1;
}

// 0x823A2BE0
void Common_util_823A2BE0(EntityAC8* body)
{
    // 0x82104BD0, by surface
    static constexpr int32_t kLandingCallouts[25] = {163, 167, 175, 181, 162, 176, 168, 185, 164, 186, 183, 184, 170,
                                                   171, 166, 169, 182, 177, 178, 165, 172, 173, 180, 179, 174};
    Entity* const entity = body->entity;
    ParticleSpawnParams& params = g_attachedFxSpawnParams;
    Vec4 position = entity->position;
    const CastHit& water = body->contacts[2];
    if (!Flag(body, kActorBodyFlagSupressWater) && water.isHit && position.y < water.position.y)
    {
        position.y = water.position.y;
        Vector3_Store(params.position, position);
        params.flags = 1;
        const char* const tag = entity->tag ? kObjectTags[entity->tag - 1] : g_nullObjectTag;
        const char* const last = std::strrchr(tag, '_');
        AssetId splash;
        if (FxEmitter_FindFootstepSplash(&splash, (last ? last : tag) + 1))
            avatar_PlayAttachedFx(entity, &splash, -1, 8, &params);
        Common_util_82223698(entity, 143, &params);
        return;
    }
    const CastHit& ground = body->contacts[0];
    uint8_t surface = static_cast<uint8_t>(body->floorSurface);
    if (!surface && ground.isHit)
        surface = ground.surface;
    if (ground.isHit && position.y - ground.position.y <= 1.25f)
        position.y = ground.position.y;
    Vector3_Store(params.position, position);
    params.flags = 1;
    const int32_t callout = kLandingCallouts[std::min<size_t>(surface, std::size(kLandingCallouts) - 1)];
    if (!Common_util_82223698(entity, callout, &params))
        Common_util_82223698(entity, 163, &params);
}

// 0x82540A10
void entityStateFlyback_util(ActorState* state, EntityAC8* body, int32_t next, int32_t dying)
{
    if (body->health == 0.0f && body->maxHealth != 0.0f && body->states.states && Common_util_821C5540(&body->states, dying))
    {
        banjoactor_util_8253D990(body, 0);
        state->nextState = dying;
    }
    else if (next)
    {
        state->nextState = next;
    }
    else
    {
        entityStateDizzy_util_823A2978(state, body);
    }
}

// 0x82279988
float entityStateDriveVehicle_util_82279988(EntityAC8* body, float amount)
{
    if (body->health <= 0.0f)
        return body->health;
    if (amount > 0.0f)
    {
        amount = scripting::Damaged(body->entity, amount);
        if (amount <= 0.0f)
            return body->health;
    }
    if (body->physicsKind == 1)
    {
        Entity* const entity = body->entity;
        entity->pulseStartTime = entity->world->clock.time;
        entity->pulseTimeLeft = 1.0f;
        entity->pulseStrength = 4.0f;
    }
    body->health = std::max(body->health - amount, 0.0f);
    if (body->health == 0.0f)
        scripting::Defeated(body->entity);
    if (!body->regeneratesHealth)
        return body->health;
    if (body->health > 0.0f)
    {
        body->regenerationDelay = 5.0f;
        return body->health;
    }
    if (!body->isRecovering)
    {
        Common_util_8227B178(body, 63);
        body->isRecovering = 1;
    }
    body->regenerationDelay = 0.0f;
    body->holdsRegeneration = 1;
    return body->health;
}

// 0x823CD478
float entityStateFall_util(EntityAC8* body, float amount)
{
    const Entity* const entity = body->entity;
    if (Flag(body, kActorBodyFlagDisableDamage) ||
        ((entity->entityKind == 2 || Common_util_82206CB0(entity)) && !Common_util_822012A8(entity)))
        return 0.0f;
    if (amount != 0.0f)
        entityStateDriveVehicle_util_82279988(body, amount);
    return amount;
}

// 0x82540520
bool entityStateFall_util_82540520(ActorState* state, const int32_t* next)
{
    EntityAC8* const body = state->body;
    if (!*next || !(body->floorFlags & 0x800000))
        return false;
    Vec4 velocity = body->entity->velocity;
    velocity.y *= -0.60000002f;
    if (velocity.y <= 8.0f)
        return false;
    Actor_SetVelocity(body, &velocity, false);
    body->targetVelocity[0] = velocity.x;
    body->targetVelocity[1] = velocity.y;
    body->targetVelocity[2] = velocity.z;
    Common_util_82223698(body->entity, 61, nullptr);
    state->nextState = *next;
    return true;
}

// 0x82230320
bool Common_util_82230320(ActorState* state, const char* name)
{
    EntityAC8* const body = state->body;
    Entity* const entity = body->entity;
    const Animation* const animation = PrimaryAnimation(entity);
    if (!animation || XuiAssetProtocol_GetTotalSize_thunk(&animation->clip) != 1 || !Animation_IsFinished(animation))
        return false;
    const char* const suffix = body->hasAnimationSuffix ? body->animationSuffix : nullptr;
    if (name)
        return entityStateDriveVehicle_util_82265BD0(entity, name, suffix) != nullptr;
    if (!body->stateEntry->animationName[0])
        return false;
    entityStateDriveVehicle_util_82265BD0(entity, body->stateEntry->animationName, suffix);
    return true;
}

// 0x8253E4A0
void entityStateDriveBuggy_util_8253E4A0(EntityAC8* body, const WorldPad* pad, float roll)
{
    float left[2];
    float right[2];
    Common_util_82230888(body->entity, pad, left, 0);
    Common_util_82230888(body->entity, pad, right, 1);
    float angles[3];
    Vector3_ToPitchYaw(&angles[0], &angles[1], Vec4{left[1], right[1], left[0], 0.0f});
    float facing[3];
    Common_util_82217FD0(body->entity, facing);
    angles[2] = Math_Remap(WrapAngle(facing[1] - angles[1]), -0.78539819f, 0.78539819f, -roll, roll);
    Common_util_822276F0(body->entity, angles);
}

// 0x8253E5A8
void entityStateDriveBuggy_util_8253E5A8(EntityAC8* body, const WorldPad* pad, float level, float down, float up,
                                         float fall, float fallUp, float gravity, float gravityUp, float speedDown,
                                         float speedUp)
{
    Entity* const entity = body->entity;
    float stick[2];
    Common_util_82230888(entity, pad, stick, 0);
    const float pushed = stick[0] * stick[0] + stick[1] * stick[1];
    float facing[3];
    Common_util_82217FD0(entity, facing);
    const float pitch = facing[0];
    const float top = body->flySpeed * body->speedLimitScale * body->speedScale;
    float speed;
    if (pitch <= level)
    {
        speed = Math_Remap(pitch, down, -level, top * speedDown, top);
    }
    else
    {
        fall = Math_Remap(pitch, level, up, fall, fallUp);
        gravity = Math_Remap(pitch, level, up, gravity, gravityUp);
        speed = Math_Remap(pitch, level, up, top, top * speedUp);
    }
    body->minVelocityY = fall;
    body->gravityScale = gravity;
    float angles[3];
    Common_util_82218850(entity, angles);
    const Vec4 velocity = cameraModeGame_util_8221EEB8(Vec4{}, angles[0], angles[1], speed * pushed);
    body->targetVelocity[0] = velocity.x;
    body->targetVelocity[1] = velocity.y;
    body->targetVelocity[2] = velocity.z;
}

namespace
{
// Whether what's in reach can be flipped: a body that moves, other than the one stood on, of an entity run here.
bool CanFlip(const void* havok, const Entity* owner, const void* standing)
{
    const uint8_t motion = HavokEntity_MotionType(havok);
    return motion != 6 && motion != 7 && havok != standing && owner && IsLocal(owner);
}

void SendFlip(Entity* entity, Entity* owner, void* havok, WorldMessageFlip* message)
{
    message->body = havok;
    Send(owner, message);
    struct FlippingMessage : WorldMessage // objMsgId_Avatar_Flipping
    {
        void* body; // 0x04, the body
    };
    FlippingMessage flipping{};
    WorldMessage_Init(&flipping, kMsgAvatarFlipping);
    flipping.body = havok;
    Send(entity, &flipping);
}
} // namespace

// 0x8253DE60
bool entityStateFlip_util(Entity* entity, float distance, float height, float radius, int32_t test)
{
    constexpr uint32_t kPropertyShapeTable = 0x2009;
    bool found = false;
    WorldMessageFlip message{};
    WorldMessage_Init(&message, kObjMsgAvatarFlip);
    message.flipper = entity;
    message.rotation = entity->rotation;
    message.flipperPosition = entity->position;
    float angles[3];
    QuaternionToAngles(entity->rotation, angles);
    if (Common_util_82217A50(entity))
    {
        float parent[3];
        Euler_FromMatrixNormalized(parent, entity->attachment->parentFrame);
        angles[1] += parent[1];
    }
    Vec4 centre = Common_util_82208AE8(entity->position, angles[1], distance);
    centre.y += height;
    const void* const standing = entity->body->contacts[0].body;

    if (void* const phantom = entity->reachPhantom)
    {
        for (int32_t i = 0; i < HavokPhantom_OverlapCount(phantom); ++i)
        {
            void* const havok = HavokCollidable_Entity(HavokPhantom_OverlapCollidable(phantom, i));
            if (!havok)
                continue;
            auto* const owner = static_cast<Entity*>(HavokEntity_UserData(havok));
            if (!CanFlip(havok, owner, standing) || !HavokEntity_HasProperty(havok, kPropertyShapeTable))
                continue;
            Vec4 low;
            Vec4 high;
            Common_util_82216F80(havok, &low, &high);
            if (!Aabb_OverlapsSphere(&centre, radius, &low, &high))
                continue;
            found = true;
            if (!test)
                SendFlip(entity, owner, havok, &message);
        }
    }

    WorldQuery* const query = Common_util_8223A330(entity->world->queries);
    query->collisionLayers = 0x100004;
    const int32_t count = WorldHook7_util_82241D38(query, &centre, radius, 4, 0, 0);
    for (int32_t i = 0; i < count; ++i)
    {
        const WorldQueryResult& result = query->results[i];
        auto* const owner = static_cast<Entity*>(HavokEntity_UserData(result.body));
        const auto* const end = reinterpret_cast<const CastHit*>(result.hits->end);
        for (auto* hit = reinterpret_cast<const CastHit*>(result.hits->begin); hit < end; ++hit)
        {
            if (!CanFlip(hit->body, owner, standing))
                continue;
            found = true;
            if (!test)
                SendFlip(entity, owner, hit->body, &message);
        }
    }
    query->ignored.end = query->ignored.data;
    query->ignored.count = 0;
    query->world->objectGrid.slotsInUse[query->slot] = 0;
    if (message.wasFlipped)
    {
        WorldMessage flipped{};
        WorldMessage_Init(&flipped, kObjMsgActorFlippedObject);
        Send(entity, &flipped);
    }
    return found;
}
