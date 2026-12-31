#include <cfloat>

#include "game/achievements.h"
#include "game/avatar_callouts.h"
#include "game/avatar_projectiles.h"
#include "game/entity_math.h"
#include "game/entity_strategy_townsfolk.h"
#include "game/game_callback3.h"
#include "game/hud_indicators.h"
#include "game/level_elements.h"
#include "game/level_shapes.h"
#include "game/object_grid.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/vehicle_spawn.h"

using namespace entity_strategy;
using actor_state::Flag;

// entityStrategyMinjo: a minjo of Showdown Town that runs from the player until it's locked up.
namespace
{
constexpr int32_t kMsgShowdownTownCheckLockupStatus = 279; // objMsgId_Banjo_ShowdownTown_CheckLockupStatus
constexpr int32_t kMsgShowdownTownGetMinjoStatus = 283;    // objMsgId_Banjo_ShowdownTown_GetMinjoStatus
constexpr int32_t kMsgShowdownTownLockupMinjo = 288;       // objMsgId_Banjo_ShowdownTown_LockupMinjo
constexpr int32_t kMsgShowdownTownSetMinjoStatus = 293;    // objMsgId_Banjo_ShowdownTown_SetMinjoStatus

constexpr int32_t kStatusLockedUp = 1;
constexpr int32_t kStatusLoose = 3;
constexpr int32_t kFirstLockupTag = 339;
constexpr int32_t kLastLockupTag = 344;
constexpr int32_t kFirstMinjoFlag = 1597; // the progress flag of a minjo is this and its tag
constexpr int32_t kBoxKind = 4;
constexpr int32_t kCalloutAlert = 190;
constexpr float kDrownTime = 10.0f;

struct MinjoStrategy : BanjoActorStrategy // 224 bytes on the Xbox
{
    int32_t status;    // 0xA0, its status
    float lockupRange; // 0xA4, how near a lockup has to be to take it
    uint8_t unkA8[4];
    float alertDuration;     // 0xAC, how long it stays alert
    float alertTimeLeft;     // 0xB0, what is left of that
    float alertSightRange;   // 0xB4, how near it sees the player once it's alert,
    float sightRange;        // 0xB8, before that, in front,
    float vehicleSightRange; // 0xBC, and while they ride
    float drownTimeLeft;     // 0xC0, the time it has left under water
    uint8_t unkC4[4];
    int32_t unkC8;           // 0xC8
    Entity* nearestLockup;   // 0xCC, the nearest lockup with room
    Entity* indicatedLockup; // 0xD0, the one with an indicator, while it's held
    int32_t wandersLockedUp; // 0xD4, set, it wanders while it's locked up
    int32_t lockupType;      // 0xD8, the object type of the lockup it's in
    int32_t lockupIndicator; // 0xDC, the type of the indicator
};

struct MinjoParams : BanjoActorStrategyParams
{
    float lockupRange;       // 0x278
    float alertSightRange;   // 0x27C
    float sightRange;        // 0x280
    float vehicleSightRange; // 0x284
    uint8_t unk288[4];
    float alertDuration;            // 0x28C
    int32_t wandersLockedUp;        // 0x290
    char lockupIndicatorName[0x40]; // 0x294
};
static_assert(sizeof(MinjoParams) == 0x2D4);

struct CheckLockupStatusMessage : WorldMessage // objMsgId_Banjo_ShowdownTown_CheckLockupStatus
{
    int32_t hasRoom; // 0x04, the answer, set by one with room
};
struct GetMinjoStatusMessage : WorldMessage // objMsgId_Banjo_ShowdownTown_GetMinjoStatus
{
    int32_t status;      // 0x04, the answer
    int32_t lockupType;  // 0x08, the lockup it's in
    int32_t hasAnswered; // 0x0C, set once answered
};
struct LockupMinjoMessage : WorldMessage // objMsgId_Banjo_ShowdownTown_LockupMinjo
{
    int32_t isLockedUp; // 0x04, the answer, set once it's locked up
    int32_t isForced;   // 0x08, set to have it whatever the lockup's state
};
struct SetMinjoStatusMessage : WorldMessage // objMsgId_Banjo_ShowdownTown_SetMinjoStatus
{
    int32_t isQuiet;    // 0x04, set to only put it there
    int32_t status;     // 0x08, the status
    int32_t lockupType; // 0x0C, the lockup's object type
    GameWorld* world; // 0x10, the world
};

struct LockupQuery // what the grid query for the lockups gets, 20 bytes used
{
    Vec4 position;   // 0x00, where the minjo is
    Entity* nearest; // 0x10, the nearest so far
};

MinjoStrategy* Self(Object* object)
{
    return static_cast<MinjoStrategy*>(object);
}

HudIndicatorSet* Indicators(const Entity* entity)
{
    return entity->world->level->indicators.levelSet;
}

void PlaceHere(Entity* entity)
{
    entity->placedPosition[0] = entity->position.x;
    entity->placedPosition[1] = entity->position.y;
    entity->placedPosition[2] = entity->position.z;
}
} // namespace

// 0x8248A358. Gives it the status; locking it up moves it into the lockup, and tells the world unless quiet.
static void entityStrategyMinjo_SetStatus(MinjoStrategy* self, int32_t status, int32_t quiet, Entity* lockup)
{
    Entity* const entity = self->entity;
    if (status == kStatusLockedUp && lockup)
    {
        const Vec4 position = lockup->position;
        Entity_MoveToPosition(entity, &position, nullptr, 0, 0);
        self->lockupType = lockup->tag;
        LockupMinjoMessage message{}; // the Xbox leaves its fields unset
        if (!quiet)
        {
            const int32_t flag = entity->tag + kFirstMinjoFlag;
            if (flag)
                Player_SetFlag(g_session.players[0], 0, static_cast<uint32_t>(flag), true);
            WorldMessage_Init(&message, kMsgShowdownTownLockupMinjo);
        }
        PlaceHere(entity);
        self->status = kStatusLockedUp;
        actorStrategy_SetState(self, kActorStrategyIdle);
        if (!quiet)
            WorldMessages_Post(entity->world, &message);
    }
    self->status = status;
}

// 0x82489980
static void entityStrategyMinjo_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(MinjoStrategy);
    sizes->paramsSize = sizeof(MinjoParams);
}

// 0x82489A28
static int32_t entityStrategyMinjo_Init(Object* object, const ObjCreateParams* objParams)
{
    MinjoStrategy* const self = Self(object);
    const auto* const params = static_cast<const MinjoParams*>(objParams);
    Entity* const entity = self->entity;
    self->lockupRange = params->lockupRange;
    self->status = kStatusLoose;
    self->alertDuration = params->alertDuration;
    self->alertTimeLeft = params->alertDuration;
    self->sightRange = params->sightRange;
    self->vehicleSightRange = params->vehicleSightRange;
    self->unkC8 = 0;
    self->alertSightRange = params->alertSightRange;
    if (entity->targetBox)
        entity->targetBox->allegiance = kBoxKind;
    entity->targetKind = kBoxKind;
    self->wandersLockedUp = params->wandersLockedUp;
    self->nearestLockup = nullptr;
    self->indicatedLockup = nullptr;
    self->lockupIndicator = HudIndicators_FindTypeByName(params->lockupIndicatorName);
    self->drownTimeLeft = kDrownTime;
    return 1;
}

// 0x8248A690. Targets the player when there is one to; whether it sees them.
static bool entityStrategyMinjo_LookForPlayer(MinjoStrategy* self)
{
    constexpr Vec4 kForward{0.0f, 0.0f, 1.0f, 0.0f};
    Entity* const entity = self->entity;
    TargetBox* const box = actorStrategy_FindTarget(self);
    if (!box)
        return false;
    actorMind_SetTarget(entity->mind, box, 0);
    if (box->kind)
        return false;
    const Entity* const player = box->entity;
    const float distance = Distance(player->position, entity->position);
    if (player->ride)
        return distance < self->vehicleSightRange;
    if (self->currentStrategy == kActorStrategyEvade || self->currentStrategy == kActorStrategyAlert)
        return distance < self->alertSightRange;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    const Vec4 forward = Vector3_RotateByEuler(angles, kForward);
    return Dot3(forward, player->position) > Dot3(forward, entity->position) && distance < self->sightRange;
}

// 0x8248A5B8. Keeps the nearest lockup with room.
static int32_t entityStrategyMinjo_KeepNearestLockup(void* entry, void* context)
{
    auto* const owner = static_cast<Entity*>(static_cast<const ObjectGridEntry*>(entry)->owner);
    auto* const query = static_cast<LockupQuery*>(context);
    if (owner->tag < kFirstLockupTag || owner->tag > kLastLockupTag)
        return 1;
    CheckLockupStatusMessage message{};
    WorldMessage_Init(&message, kMsgShowdownTownCheckLockupStatus);
    Send(owner, &message);
    if (message.hasRoom && (!query->nearest || DistanceSq(owner->position, query->position) <
                                                DistanceSq(query->nearest->position, query->position)))
    {
        query->nearest = owner;
    }
    return 1;
}

// 0x8248A4C8. Locks it up in the nearest lockup, once that is near enough and takes it.
static void entityStrategyMinjo_LockUpWhenNear(MinjoStrategy* self)
{
    Entity* const entity = self->entity;
    Entity* const lockup = self->nearestLockup;
    if (!lockup || !(Distance(lockup->position, entity->position) < self->lockupRange))
        return;
    LockupMinjoMessage message{}; // the Xbox leaves isForced unset
    WorldMessage_Init(&message, kMsgShowdownTownLockupMinjo);
    message.isLockedUp = 0;
    Send(lockup, &message);
    if (!message.isLockedUp)
        return;
    actorMind_ClearGoals(entity->mind, nullptr);
    entityStrategyMinjo_SetStatus(self, kStatusLockedUp, 0, lockup);
    if (!entity->noCarryCount)
        entity->noCarryCount = 1;
}

// Port-only: puts it back where it was placed once it has been under water for ten seconds.
static void StepUnderWater(MinjoStrategy* self, Entity* entity, GameWorld* world)
{
    constexpr float kNoAngles[3] = {0.0f, 0.0f, 0.0f}; // flt_82105ED0
    const Vec4 position = entity->position;
    float height = FLT_MIN;
    if (self->currentStrategy == kActorStrategyDizzy || !world->water ||
        !LevelWater_GetHeight(world->water, &position.x, &height, nullptr, 0) || height < position.y)
    {
        self->drownTimeLeft = kDrownTime;
    }
    else if (CountDown(&self->drownTimeLeft, entity->frameTime))
    {
        const Vec4 setup = SetupPosition(entity);
        Entity_StartWarp(entity, &setup, kNoAngles, nullptr, 1, 1);
        self->drownTimeLeft = kDrownTime;
    }
}

// Port-only: finds the nearest lockup, and while the minjo is held has an indicator on it.
static void FindLockup(MinjoStrategy* self, Entity* entity)
{
    constexpr float kRadius = 200.0f;
    constexpr int32_t kGridTypeAny = 0;
    ObjectGrid* const grid = &entity->world->objectGrid;
    LockupQuery query{entity->position, nullptr};
    const int32_t slot = ObjectGrid_ClaimQuerySlot(grid);
    ObjectGrid_QueryCube(grid, &query.position, kRadius, kGridTypeAny, entityStrategyMinjo_KeepNearestLockup, slot, &query);
    grid->slotsInUse[slot] = 0;
    self->nearestLockup = query.nearest;

    Profile* const player = g_session.players[0];
    if (!IsHeld(entity))
    {
        if (self->indicatedLockup)
        {
            HudIndicators_Remove(Indicators(entity), player, reinterpret_cast<Object*>(self->indicatedLockup), nullptr);
            self->indicatedLockup = nullptr;
        }
    }
    else if (self->nearestLockup && self->indicatedLockup != self->nearestLockup)
    {
        if (self->indicatedLockup)
            HudIndicators_Remove(Indicators(entity), player, reinterpret_cast<Object*>(self->indicatedLockup), nullptr);
        self->indicatedLockup = self->nearestLockup;
        HudIndicators_Add(entity->world, Indicators(entity), player, reinterpret_cast<Object*>(self->nearestLockup), nullptr,
                          self->lockupIndicator, 1, 0, nullptr, false);
    }
}

// 0x82489AE0
static void entityStrategyMinjo_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                      GameWorld* world)
{
    constexpr float kHomeRadius = 50.0f;
    MinjoStrategy* const self = Self(object);
    banjoactorStrategy_Step(object, mind, body, entity, world);
    const bool seen = entityStrategyMinjo_LookForPlayer(self);
    if (Entity_IsGroupReleased(entity) && Flag(body, kActorBodyFlagIsDizzy) && self->currentStrategy != kActorStrategyDizzy)
        actorStrategy_SetState(self, kActorStrategyDizzy);
    StepUnderWater(self, entity, world);
    FindLockup(self, entity);

    switch (self->currentStrategy)
    {
    case kActorStrategyAlert:
        if (!entity->noCarryCount)
            entity->noCarryCount = 1;
        if (seen)
        {
            actorMind_ClearGoals(mind, nullptr);
            Entity_RunCallouts(entity, kCalloutAlert, nullptr);
            actorStrategy_SetState(self, kActorStrategyEvade);
            break;
        }
        self->alertTimeLeft -= entity->frameTime;
        if (self->alertTimeLeft <= 0.0f)
        {
            actorStrategy_SetState(self, kActorStrategyIdle);
            Entity_RunCallouts(entity, kCalloutAlert, nullptr);
        }
        else if (!HasGoals(mind))
        {
            PlayAction(mind, "alert");
        }
        break;
    case kActorStrategyDizzy:
        if (entity->noCarryCount)
            --entity->noCarryCount;
        if (!Flag(body, kActorBodyFlagIsDizzy) && !Flag(body, kActorBodyFlagIsInKnockDown) &&
            !Flag(body, kActorBodyFlagIsBeingHit))
        {
            actorStrategy_SetState(self, self->status == kStatusLoose ? kActorStrategyAlert : kActorStrategyIdle);
        }
        if (self->status == kStatusLoose)
            entityStrategyMinjo_LockUpWhenNear(self);
        break;
    case kActorStrategyEvade:
        if (!seen)
        {
            actorStrategy_SetState(self, kActorStrategyAlert);
            self->alertTimeLeft = self->alertDuration;
        }
        else if (!HasGoals(mind))
        {
            PlayAction(mind, "evade");
        }
        break;
    case kActorStrategyFar:
        if (!Flag(body, kActorBodyFlagIsDizzy))
            actorStrategy_SetState(self, kActorStrategyIdle);
        break;
    case kActorStrategyIdle:
        if (!entity->noCarryCount)
            entity->noCarryCount = 1;
        if (!HasGoals(mind) && !seen && self->status == kStatusLoose)
        {
            if (Distance(SetupPosition(entity), entity->position) <= kHomeRadius)
            {
                PlayAction(mind, "wander");
                Entity_RunCallouts(entity, kCalloutAlert, nullptr);
            }
            else
            {
                PlayAction(mind, "returntosetup");
            }
        }
        if (self->status == kStatusLoose && seen)
        {
            actorMind_ClearGoals(mind, nullptr);
            actorStrategy_SetState(self, kActorStrategyEvade);
            PlayAction(mind, "evade");
        }
        else if (self->status == kStatusLockedUp && !HasGoals(mind))
        {
            PlayAction(mind, self->wandersLockedUp ? "wander" : "captured");
        }
        break;
    default:
        break;
    }
}

// 0x8248A078
static void entityStrategyMinjo_HandleMessage(Object* object, void* message)
{
    MinjoStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    banjoactorStrategy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgAvatarHitByActor:
        Entity_WasHitByPlayerInShowdownTown(entity, static_cast<const WorldMessageHitByActor*>(message)->attacker, nullptr);
        break;
    case kMsgActorFindAttackReaction:
    {
        auto* const reaction = static_cast<AttackReactionMessage*>(message);
        reaction->isAnswered = 1;
        reaction->reaction = entity->isHeld ? 0 : 2;
        if (!entity->isHeld)
            actorStrategy_SetState(self, kActorStrategyDizzy);
        break;
    }
    case kObjMsgSceneActorHit:
    {
        const auto* const hit = static_cast<const WorldMessageActorHit*>(message);
        if (hit->actor == entity)
            Entity_WasHitByPlayerInShowdownTown(entity, hit->attacker, entity->body->attacker);
        break;
    }
    case kObjMsgSceneBegin:
        Entity_MarkForWarpPads(entity);
        break;
    case kObjMsgBanjoChallengeCollectedObject:
        if (reinterpret_cast<const Entity*>(static_cast<const WorldMessageCollectedObject*>(message)->object) != entity)
            break;
        PlaceHere(entity);
        self->status = kStatusLockedUp;
        actorStrategy_SetState(self, kActorStrategyIdle);
        break;
    case kMsgShowdownTownGetMinjoStatus:
    {
        auto* const status = static_cast<GetMinjoStatusMessage*>(message);
        status->status = self->status;
        status->lockupType = self->lockupType;
        status->hasAnswered = 1;
        break;
    }
    case kMsgShowdownTownSetMinjoStatus:
    {
        const auto* const status = static_cast<const SetMinjoStatusMessage*>(message);
        if (!status->isQuiet || status->status != kStatusLockedUp)
        {
            self->status = status->status;
            break;
        }
        Entity* const lockup = FindByTag(status->world, status->lockupType);
        if (!lockup)
            break;
        LockupMinjoMessage take{};
        WorldMessage_Init(&take, kMsgShowdownTownLockupMinjo);
        take.isLockedUp = 0;
        take.isForced = 1;
        Send(lockup, &take);
        if (take.isLockedUp)
            entityStrategyMinjo_SetStatus(self, status->status, status->isQuiet, lockup);
        break;
    }
    default:
        break;
    }
}

// 0x8248A2C8
static void entityStrategyMinjo_OnEnter(Object* object, int32_t state, int32_t old)
{
    MinjoStrategy* const self = Self(object);
    switch (state)
    {
    case kActorStrategyAttackKnockDown:
    case kActorStrategyEvade:
        PlayAction(Mind(self), "evade");
        break;
    case kActorStrategyFar:
        PlayAction(Mind(self), "wander");
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x82489998
const ObjectClass* EntityStrategyMinjo_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyMinjo_GetSize, entityStrategyMinjo_Init, ObjectClass_DoNothing, entityStrategyMinjo_HandleMessage,
         nullptr},
        entityStrategyMinjo_Step,
        ObjectClass_DoNothing,
        entityStrategyMinjo_OnEnter,
        actorStrategy_OnLeave};
    return &objectClass;
}
