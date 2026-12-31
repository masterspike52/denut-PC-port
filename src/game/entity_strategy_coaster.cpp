#include <algorithm>

#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/achievements.h"
#include "game/avatar_callouts.h"
#include "game/avatar_projectiles.h"
#include "game/avatars_misc_util.h"
#include "game/collision_info.h"
#include "game/entity_strategy_townsfolk.h"
#include "game/game_callback3.h"
#include "game/level_shapes.h"
#include "game/player_stats.h"
#include "game/rope_ends.h"
#include "game/session.h"
#include "game/state_water.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"

using namespace entity_strategy;
using actor_state::Flag;
using actor_state::Random;

namespace
{
constexpr int32_t kVehicleType = 267;

// CoasterStrategy::mode, how it gets about.
enum CoasterMode : int32_t
{
    kCoasterGround = 0,
    kCoasterWater = 1, // nothing here sets it
    kCoasterAir = 2,
};

struct CoasterStrategy : BanjoActorStrategy // 256 bytes on the Xbox
{
    float targetRange;     // 0xA0, how far off it finds a target, 0 for any
    float searchDelay;     // 0xA4, the time until it looks again
    float carriedTimeLeft; // 0xA8, how long it stays carried once nothing holds it
    int32_t holderCount;   // 0xAC, how many hold it
    float carriedTime;     // 0xB0, what carriedTimeLeft starts from: its stat 32
    int32_t mode;          // 0xB4, a CoasterMode
    float modeTimeLeft;    // 0xB8, the time left of that
    int32_t isLandedOn;    // 0xBC, set when a vehicle came down on it, there and that way
    Vec4 contactNormal;    // 0xC0, the contact's normal
    Vec4 contactPoint;     // 0xD0, and point
    float initialFriction;           // 0xE0, its body's at the start
    int32_t canFly;        // 0xE4, set, it flies
    float minFlyTime;      // 0xE8, for how long at least
    float maxFlyTime;      // 0xEC, and at most
    float minGroundTime;   // 0xF0, how long it stays on the ground at least
    float maxGroundTime;   // 0xF4, and at most
};
struct CoasterParams : BanjoActorStrategyParams
{
    float targetRange;   // 0x278
    int32_t canFly;      // 0x27C
    float minFlyTime;    // 0x280
    float maxFlyTime;    // 0x284
    float minGroundTime; // 0x288
    float maxGroundTime; // 0x28C
    uint8_t unk290[4];
};
static_assert(sizeof(CoasterParams) == 0x294);

CoasterStrategy* Self(Object* object)
{
    return static_cast<CoasterStrategy*>(object);
}

// Whether the box is in its shape and near enough.
bool InReach(const CoasterStrategy* self, const Entity* entity, const TargetBox* box)
{
    if (entity->targetShape && !LevelShape_ContainsPoint(&box->shape.base, entity->targetShape))
        return false;
    return self->targetRange == 0.0f || DistanceSq(entity->position, box->shape.base) < self->targetRange * self->targetRange;
}

// Drops the goals of the old mode for those of the new.
void ChangeMode(CoasterStrategy* self, ActorBody* body, int32_t bodyMode, float min, float max, int32_t mode)
{
    if (body->bodyMode != bodyMode)
        body->wantedBasis = bodyMode;
    self->modeTimeLeft = RandomBetween(min, max);
    Entity_SetNavigationObstacle(body->entity, mode == kCoasterGround);
    self->mode = mode;
    actorMind_ClearGoals(Mind(self), nullptr);
}
} // namespace

// 0x8247C420
static void entityStrategyCoaster_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(CoasterStrategy);
    sizes->paramsSize = sizeof(CoasterParams);
}

// 0x8247C438
static int32_t entityStrategyCoaster_Init(Object* object, const ObjCreateParams* params)
{
    constexpr int32_t kFindByMessage = -2;
    CoasterStrategy* const self = Self(object);
    const auto* const own = static_cast<const CoasterParams*>(params);
    self->targetRange = own->targetRange;
    self->searchDelay = Random() + 1.0f;
    self->carriedTimeLeft = 0.0f;
    self->holderCount = 0;
    self->canFly = own->canFly;
    self->minFlyTime = own->minFlyTime;
    self->maxFlyTime = own->maxFlyTime;
    self->minGroundTime = own->minGroundTime;
    self->maxGroundTime = own->maxGroundTime;
    self->mode = kCoasterGround;
    self->modeTimeLeft = 0.0f;
    self->entity->collisionInfo.effectRow = kFindByMessage;
    return 1;
}

// 0x8247D1A8. Takes off and lands as its times run out.
static void entityStrategyCoaster_UpdateMode(CoasterStrategy* self)
{
    constexpr int32_t kBodyWalks = 2;
    constexpr int32_t kBodyFlies = 1;
    ActorBody* const body = self->entity->body;
    if (self->mode != kCoasterGround || Flag(body, kActorBodyFlagIsOnTheFloor))
        CountDown(&self->modeTimeLeft, body->entity->frameTime);
    if (self->modeTimeLeft > 0.0f)
        return;
    if (self->mode == kCoasterAir)
        ChangeMode(self, body, kBodyWalks, self->minGroundTime, self->maxGroundTime, kCoasterGround);
    else if (self->mode == kCoasterGround && self->canFly)
        ChangeMode(self, body, kBodyFlies, self->minFlyTime, self->maxFlyTime, kCoasterAir);
}

// 0x8247D368. Notes a vehicle on top of it; whether it stands clear of any, and has landed if it was carried or down.
static bool entityStrategyCoaster_IsClearOfVehicles(CoasterStrategy* self, const Entity* entity,
                                                        const ActorBody* body)
{
    constexpr uint32_t kContactFromForce = 2;
    constexpr int32_t kWindUpDuckTag = 183;
    constexpr int32_t kWindUpWhaleTag = 195;
    const bool out = self->currentStrategy == kActorStrategyKnockedDown || self->currentStrategy == kActorStrategyCarried;
    self->isLandedOn = 0;
    self->contactNormal = Vec4{};
    self->contactPoint = Vec4{};
    const auto* const end = InlineArray_End<CollisionContact>(entity->collisionInfo.contacts);
    for (const auto* contact = InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts); contact < end; ++contact)
    {
        const auto* const other = static_cast<const Entity*>(contact->otherEntity);
        if (!other || (contact->flags & kContactFromForce) || other->type != kVehicleType)
            continue;
        if (contact->normal.y < 0.0f)
        {
            self->isLandedOn = 1;
            self->contactNormal = contact->normal;
            self->contactPoint = contact->point;
            return false;
        }
        if (out)
            return false;
    }
    if (!out || Flag(body, kActorBodyFlagIsOnTheFloor))
        return true;
    if (entity->tag != kWindUpDuckTag && entity->tag != kWindUpWhaleTag)
        return false;
    return Flag(body, kActorBodyFlagIsAtWaterTop);
}

// 0x8247CF90. Its target, or the one it finds in reach.
static TargetBox* entityStrategyCoaster_FindTargetInReach(CoasterStrategy* self, ActorMind* mind, Entity* entity)
{
    if (mind->target)
        return mind->target;
    TargetBox* const found = actorStrategy_FindTarget(self);
    if (!found || !InReach(self, entity, found))
        return nullptr;
    actorMind_SetTarget(mind, found, 0);
    return found;
}

// 0x8247C4E0
static void entityStrategyCoaster_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                        GameWorld* world)
{
    constexpr int32_t kWorldKind = 7;
    constexpr int32_t kWindUpBullTag = 179;
    constexpr uint8_t kMaterial = 12;
    constexpr uint32_t kAchievement = 0x19;
    CoasterStrategy* const self = Self(object);
    banjoactorStrategy_Step(object, mind, body, entity, world);
    entityStrategyCoaster_UpdateMode(self);
    const bool clear = entityStrategyCoaster_IsClearOfVehicles(self, entity, body);
    if (actorStrategy_CanChangeStrategy(self))
    {
        if (IsHelpless(body))
            actorStrategy_SetState(self, kActorStrategyKnockedDown);
        else if (Flag(body, kActorBodyFlagIsInContainer) || Flag(body, kActorBodyFlagIsDizzy))
            actorStrategy_SetState(self, kActorStrategyCarried);
    }
    if (Flag(body, kActorBodyFlagIsAtWaterTop))
        Entity_LeaveWaterRipple(entity, true, false);
    switch (self->currentStrategy)
    {
    case kActorStrategyAttackKnockDown:
    {
        const TargetBox* const target = mind->target;
        if (!target)
        {
            actorStrategy_SetState(self, kActorStrategyFar);
            break;
        }
        if (CountDown(&self->searchDelay, entity->frameTime))
        {
            self->searchDelay = Random() + 1.0f;
            if (!InReach(self, entity, target))
            {
                DropTarget(mind);
                actorStrategy_SetState(self, kActorStrategyFar);
                break;
            }
        }
        if (!HasGoals(mind))
            PlayAction(mind, "attack");
        break;
    }
    case kActorStrategyCarried:
        if (!self->holderCount && self->carriedTimeLeft <= 0.0f && clear)
            actorStrategy_SetState(self, kActorStrategyFar);
        else if (!Flag(body, kActorBodyFlagIsDizzy))
            actorStrategy_SetState(self, kActorStrategyCarried);
        break;
    case kActorStrategyEvade:
        if (!mind->target || !HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    case kActorStrategyFar:
        if (world->levelNumber == kWorldKind)
        {
            if (!entity->isPlayerNear)
                entity->isPlayerNear = 1;
        }
        else
        {
            actorStrategy_UpdatePlayerNear(self, -1.0f);
        }
        if (!entity->isPlayerNear)
            break;
        if (!clear && actorStrategy_CanChangeStrategy(self))
            actorStrategy_SetState(self, kActorStrategyCarried);
        if (CountDown(&self->searchDelay, entity->frameTime))
        {
            self->searchDelay = Random() + 1.0f;
            if (entityStrategyCoaster_FindTargetInReach(self, mind, entity))
            {
                actorStrategy_SetState(self, kActorStrategyEvade);
                break;
            }
        }
        if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    case kActorStrategyKnockedDown:
        if (HasGoals(mind) || IsHelpless(body) || !Entity_IsGroupReleased(entity))
            break;
        if (self->holderCount > 0 || self->carriedTimeLeft > 0.0f || Flag(body, kActorBodyFlagIsDizzy))
            actorStrategy_SetState(self, kActorStrategyCarried);
        else if (clear)
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    default:
        break;
    }
    const CastHit& ground = body->contacts[0];
    if (entity->tag != kWindUpBullTag || !ground.isHit || ground.surface != kMaterial)
        return;
    for (int32_t slot = 0; slot < g_session.playerCount; ++slot)
        Player_AwardAchievement(Session_GetLocalPlayerInSlot(slot, false), kAchievement);
}

// 0x8247D050. Keeps it carried while something holds it, and runs carriedTimeLeft down once it lands.
static void entityStrategyCoaster_UpdateCarried(CoasterStrategy* self)
{
    constexpr uint8_t kMotionKeyframed = 6;
    constexpr uint8_t kMotionFixed = 7;
    constexpr uint8_t kPlaceWater = 2;
    const Entity* const entity = self->entity;
    const ActorBody* const body = entity->body;
    Entity* const owner = body->entity;
    if (actorStrategy_CanChangeStrategy(self))
    {
        const void* const ground = body->contacts[0].isHit ? body->contacts[0].body : nullptr;
        if (self->holderCount)
        {
            if (self->currentStrategy != kActorStrategyCarried)
                actorStrategy_SetState(self, kActorStrategyCarried);
        }
        else if (ground && self->currentStrategy == kActorStrategyCarried)
        {
            const uint8_t motion = HavokEntity_MotionType(ground);
            if (motion == kMotionFixed || motion == kMotionKeyframed)
                actorStrategy_SetState(self, kActorStrategyFar);
        }
    }
    const bool afloat = entity->navigationPlace == kPlaceWater && (owner->isPartlySubmerged || owner->isProbeInWater);
    if (!self->holderCount && (afloat || Flag(body, kActorBodyFlagIsOnTheFloor)) &&
        !Flag(body, kActorBodyFlagIsInContainer))
    {
        CountDown(&self->carriedTimeLeft, owner->frameTime);
    }
    if (self->currentStrategy == kActorStrategyCarried && owner->rigidBody)
        hkpEntity_Activate(owner->rigidBody);
}

// 0x8247D480. Slips out sideways from under a vehicle that came down on it.
static void entityStrategyCoaster_SlipFromUnderVehicle(CoasterStrategy* self, Entity* entity, const ActorBody* body)
{
    constexpr float kPushSpeed = 10.0f;
    void* const rigid = entity->rigidBody;
    if (!rigid)
        return;
    if (!self->isLandedOn)
    {
        HavokEntity_SetFrictionAndRestitution(rigid, self->initialFriction, HavokEntity_Restitution(rigid));
        return;
    }
    if (Flag(body, kActorBodyFlagIsInContainer))
        return;
    HavokEntity_SetFrictionAndRestitution(rigid, 0.0f, HavokEntity_Restitution(rigid));
    const Vec4 up = body->contacts[0].isHit ? body->contacts[0].normal : Vec4{0.0f, 1.0f, 0.0f, 0.0f};
    const Vec4 way = Vec3_Cross(up, Vec3_Cross(self->contactNormal, up));
    const float size =
        hkpRigidBody_getMass(HavokEntity_Motion(rigid)) * kPushSpeed * (entity->frameTime * kXboxFrameRate);
    const Vec4 impulse = {way.x * size, way.y * size, way.z * size, way.w * size};
    hkpEntity_Activate(rigid);
    HavokMotion_ApplyPointImpulse(HavokEntity_Motion(rigid), &impulse, &self->contactPoint);
    self->contactNormal = Vec4{};
    self->contactPoint = Vec4{};
    self->isLandedOn = 0;
}

// 0x8247CA18
static void entityStrategyCoaster_LateStep(Object* object, ActorMind*, ActorBody* body, Entity* entity,
                                        GameWorld*)
{
    CoasterStrategy* const self = Self(object);
    if (self->currentStrategy == kActorStrategyKnockedDown)
        hkpEntity_Activate(entity->rigidBody);
    entityStrategyCoaster_UpdateCarried(self);
    entityStrategyCoaster_SlipFromUnderVehicle(self, entity, body);
}

// 0x8247CA68
static void entityStrategyCoaster_HandleMessage(Object* object, void* message)
{
    constexpr int32_t kCalloutCarried = 159;
    constexpr uint8_t kStatCarriedTime = 32;
    constexpr uint32_t kProperty = 0x2022;
    CoasterStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    ActorBody* const body = entity->body;
    banjoactorStrategy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgAvatarCarryActionAdded:
        self->carriedTimeLeft = self->carriedTime;
        ++self->holderCount;
        if (actorStrategy_CanChangeStrategy(self))
            actorStrategy_SetState(self, kActorStrategyCarried);
        Entity_RunCallouts(body->entity, kCalloutCarried, nullptr);
        break;
    case kMsgAvatarCarryActionLost:
        --self->holderCount;
        break;
    case kObjMsgAvatarSceneInsertHavok:
        if (void* const rigid = body->entity->rigidBody)
        {
            hkpWorldObject_AddProperty(rigid, kProperty, 1);
            self->initialFriction = HavokEntity_Friction(rigid);
        }
        break;
    case kMsgActorFindAttackReaction:
    {
        auto* const ask = static_cast<AttackReactionMessage*>(message);
        if (body->physicsKind != 1)
            break;
        if (self->holderCount > 0)
        {
            ask->reaction = 0;
            ask->isAnswered = 1;
            break;
        }
        const AttackReactionSource* const source = ask->source;
        if (source->attacker && source->attacker->body->attackingCount)
            ask->reaction = 4;
        else if (source->knocksDown)
            ask->reaction = 2;
        else
            break;
        ask->isAnswered = 1;
        break;
    }
    case kObjMsgSceneBegin:
        self->carriedTime = Entity_GetStat(body->entity, kStatCarriedTime);
        break;
    case kVehicleMsgHitByEMP:
        // The Xbox skips this when the sender's mind, not its entity, is this entity, which never holds.
        if (actorStrategy_CanChangeStrategy(self))
            actorStrategy_SetState(self, kActorStrategyCarried);
        self->carriedTimeLeft += static_cast<const VehicleMessageEMP*>(message)->duration;
        break;
    case kMsgBanjoAvatarInContainer:
        self->carriedTimeLeft = self->carriedTime;
        break;
    case avatars_misc::kMsgZapperState:
        actor_state::PutFlag(body, kActorBodyFlagIsBeingZapped,
                             static_cast<const VehicleMessageInt*>(message)->value != 0);
        break;
    case kObjMsgBanjoAvatarStickyBallAttach:
        ++self->holderCount;
        break;
    case kObjMsgBanjoAvatarStickyBallDetach:
        self->carriedTimeLeft = self->carriedTime;
        --self->holderCount;
        break;
    case kObjMsgBanjoAvatarGrabIsConnectorAttachmentStillValid:
        static_cast<WorldMessageStillValid*>(message)->isValid = entity->buggy == nullptr;
        break;
    case kObjMsgBanjoChallengeObjectsInitialised:
    case kMsgBanjoChallengeNotifyFinish:
        if (!entity->removalLink.prev)
        {
            const Vec4 position = SetupPosition(entity);
            Entity_MoveToPosition(entity, &position, entity->placedAngles, 0, 0);
        }
        break;
    default:
        break;
    }
}

// 0x8247CD28
static void entityStrategyCoaster_OnEnter(Object* object, int32_t state, int32_t old)
{
    constexpr int32_t kBodyState = 141;
    CoasterStrategy* const self = Self(object);
    ActorMind* const mind = Mind(self);
    ActorBody* const body = self->entity->body;
    switch (state)
    {
    case kActorStrategyAttackKnockDown:
        PlayAction(mind, "attack");
        break;
    case kActorStrategyCarried:
        ++self->busyCount;
        if (!Flag(body, kActorBodyFlagIsDizzy) && !Flag(body, kActorBodyFlagIsInKnockDown) &&
            !Flag(body, kActorBodyFlagIsBeingHit) && !Flag(body, kActorBodyFlagUnderSuckUpControl) &&
            !Flag(body, kActorBodyFlagIsBeingZapped))
        {
            actorMind_ClearGoals(mind, nullptr);
            PlayAction(mind, "carried");
        }
        self->carriedTimeLeft = self->carriedTime;
        ++body->mover->playsImpactCallout;
        break;
    case kActorStrategyEvade:
        PlayAction(mind, "evade");
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    case kActorStrategyFar:
        DropTarget(mind);
        if (body->startState == kBodyState)
            break;
        if (self->mode == kCoasterGround)
            PlayAction(mind, !self->canFly || Flag(body, kActorBodyFlagIsOnTheFloor) ? "wander" : "findperch");
        else if (self->mode == kCoasterWater)
            PlayAction(mind, "wanderwater");
        else if (self->mode == kCoasterAir)
            PlayAction(mind, "wanderair");
        break;
    case kActorStrategyKnockedDown:
        actorMind_ClearGoals(mind, nullptr);
        self->carriedTimeLeft = self->carriedTime;
        ++self->busyCount;
        ++body->mover->playsImpactCallout;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x8247CF10
static void entityStrategyCoaster_OnLeave(Object* object, int32_t old, int32_t)
{
    CoasterStrategy* const self = Self(object);
    switch (old)
    {
    case kActorStrategyCarried:
    case kActorStrategyKnockedDown:
        --self->busyCount;
        --self->entity->body->mover->playsImpactCallout;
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

// 0x821F4278
const ObjectClass* EntityStrategyCoaster_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyCoaster_GetSize, entityStrategyCoaster_Init, ObjectClass_DoNothing,
         entityStrategyCoaster_HandleMessage, nullptr},
        entityStrategyCoaster_Step,
        entityStrategyCoaster_LateStep,
        entityStrategyCoaster_OnEnter,
        entityStrategyCoaster_OnLeave,
    };
    return &objectClass;
}
