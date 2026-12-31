#include <algorithm>
#include <cmath>

#include "core/inline_array.h"
#include "game/actor_drone.h"
#include "game/avatar_buggy.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_mind_common.h"
#include "game/entity_phantom.h"
#include "game/entity_strategy_gruntbot.h"
#include "game/entity_strategy_townsfolk.h"
#include "game/game_callback3.h"
#include "game/info_point_display.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/world_path.h"
#include "libraries/havok.h"

using namespace entity_strategy;
using actor_state::ClearFlag;
using actor_state::Flag;

// entityStrategyPolice: patrols Showdown Town in a police buggy and chases whoever breaks the law.
namespace
{
constexpr int32_t kMsgGetContainerVehicle = 199;       // objMsgId_Banjo_Avatar_GetContainerVehicle
constexpr int32_t kMsgJiggyDisintegrate = 268;         // objMsgId_Banjo_Jiggy_Disintegrate
constexpr int32_t kMsgShowdownTownGetJinjoStatus = 282; // objMsgId_Banjo_ShowdownTown_GetJinjoStatus
constexpr int32_t kMsgShowdownTownGetSpeedLimit = 284; // objMsgId_Banjo_ShowdownTown_GetSpeedLimit
constexpr uint32_t kPropertyDrivenFast = 0x2017;            // on the buggy's body while it's after its target
constexpr uint32_t kPropertyBuggy = 0x2018;             // on a buggy's body
constexpr uint32_t kPropertyInContainer = 0x2024;
constexpr int32_t kPhysicsEntity = 54; // object type of a buggy
constexpr int32_t kFirstJinjoTag = 137;
constexpr int32_t kLastJinjoTag = 141;
constexpr int32_t kJiggyTag = 327;
constexpr int32_t kFirstCrime = 1741; // the flag ids crimes are known by
constexpr int32_t kCrimeCarryingJiggy = 1747;
constexpr int32_t kLastCrime = 1748;
constexpr uint32_t kDrawnWhenTiny = 0x400000;
constexpr uint32_t kSeeThrough = 0x20;

struct PoliceStrategy : BanjoActorStrategy // 496 bytes on the Xbox
{
    AssetId buggyAsset;             // 0xA0, its buggy
    alignas(16) EntityPhantom watchBox; // 0xB0, the box ahead it watches for crimes in
    float minPatrolTime;           // 0x180, the least time it patrols
    float maxPatrolTime;           // 0x184, and the most
    float patrolTimeLeft;          // 0x188, what is left of it
    float watchBoxSize;            // 0x18C, the size of watchBox
    float speedLimit;              // 0x190, the town's speed limit
    float ramStrength;             // 0x194, its buggy's ramStrength while it chases
    int32_t chasePropertySteps;    // 0x198, the steps kPropertyDrivenFast has been on
    int32_t buggyEffectOver;       // 0x19C, set once its buggy's effect is over
    float fadeInTimeLeft;          // 0x1A0, how long it still fades in
    float fadeInTime;              // 0x1A4, of this
    int32_t hasSirenOn;            // 0x1A8, set while its light and siren are on
    Entity* helpedOfficer;         // 0x1AC, the officer it helps
    int32_t contactState;          // 0x1B0, the state its contacts ask for, or kActorStrategyNull
    float chaseTimes[8];           // 0x1B4, how long it chases for each crime
    float unk1D4;                  // 0x1D4
    AssetId buggyBadge;            // 0x1D8, the badge of its damaged buggy, or 0
    int32_t showsBuggyBadge;       // 0x1DC, set while the badge is on
    uint32_t sirenCue;             // 0x1E0, the siren's cue, or 0
    AudioEmitterHandle sirenSound; // 0x1E4, and its sound
};

struct PoliceParams : BanjoActorStrategyParams
{
    AssetId buggyAsset;  // 0x278
    float minPatrolTime; // 0x27C
    float maxPatrolTime; // 0x280
    float watchBoxSize;  // 0x284
    float ramStrength;   // 0x288
    float chaseTimes[8]; // 0x28C
    float unk2AC;        // 0x2AC, unk1D4
    AssetId buggyBadge;  // 0x2B0
    uint32_t sirenCue;   // 0x2B4
};
static_assert(sizeof(PoliceParams) == 0x2B8);

struct SpeedLimitMessage : WorldMessage // objMsgId_Banjo_ShowdownTown_GetSpeedLimit
{
    float speedLimit; // 0x04, the answer
};
struct JinjoStatusMessage : WorldMessage // objMsgId_Banjo_ShowdownTown_GetJinjoStatus
{
    int32_t status;      // 0x04, the answer
    int32_t hasAnswered; // 0x08, set once answered
};
struct ContainerVehicleMessage : WorldMessage // objMsgId_Banjo_Avatar_GetContainerVehicle
{
    uint8_t unk04[4];
    Entity* vehicle; // 0x08, the answer
};

PoliceStrategy* Self(Object* object)
{
    return static_cast<PoliceStrategy*>(object);
}

AvatarBuggy* Buggy(const Entity* entity)
{
    return static_cast<AvatarBuggy*>(entity->buggy);
}

TargetBox* Target(const Entity* entity)
{
    return entity->mind ? entity->mind->target : nullptr;
}

void StopSiren(PoliceStrategy* self)
{
    if (AudioEmitter_IsPlaying(&self->sirenSound))
        AudioEmitter_Release(&self->sirenSound, true, 0);
}
} // namespace

// 0x8248E9A0
static void entityStrategyPolice_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(PoliceStrategy);
    sizes->paramsSize = sizeof(PoliceParams);
}

// 0x8248E9B8
static int32_t entityStrategyPolice_Init(Object* object, const ObjCreateParams* objParams)
{
    PoliceStrategy* const self = Self(object);
    const auto* const params = static_cast<const PoliceParams*>(objParams);
    Entity* const entity = self->entity;
    self->buggyAsset = params->buggyAsset;
    self->minPatrolTime = params->minPatrolTime;
    self->maxPatrolTime = params->maxPatrolTime;
    self->watchBoxSize = params->watchBoxSize;
    self->speedLimit = 0.0f;
    self->ramStrength = params->ramStrength;
    self->hasSirenOn = 0;
    self->contactState = kActorStrategyNull;
    self->sirenCue = params->sirenCue;
    std::copy_n(params->chaseTimes, 8, self->chaseTimes);
    self->unk1D4 = params->unk2AC;
    self->buggyBadge = params->buggyBadge;
    self->showsBuggyBadge = 0;
    entity->drawFlags |= kDrawnWhenTiny;
    actorBody_AddInvulnerability(entity->body, 63);
    return 1;
}

// 0x8248EAA0
static void entityStrategyPolice_Destroy(Object* object)
{
    actorBody_RemoveInvulnerability(Self(object)->entity->body, 63);
}

// Port-only: puts the badge over it while its buggy is damaged and the player is within 50 metres.
static void UpdateBadge(PoliceStrategy* self)
{
    constexpr float kBadgeDistanceSq = 2500.0f; // flt_82D9EFAC
    Entity* const entity = self->entity->body->entity;
    GameWorld* const world = entity->world;
    const Entity* const player = World_GetLocalPlayerActor(world);
    const Entity* const buggy = entity->buggy;
    if (!self->buggyBadge || !buggy || !player)
        return;
    ObjectHealthBadges* const badges = world->level->display->healthBadges;
    const bool shown = DistanceSq(entity->position, player->position) < kBadgeDistanceSq && buggy->buggyHealth < 1.0f &&
                       buggy->buggyHealth > 0.0f;
    if (shown && !self->showsBuggyBadge)
    {
        self->showsBuggyBadge = 1;
        ObjectHealthBadges_AddIconInAllViewports(badges, reinterpret_cast<Object*>(entity), &self->buggyBadge);
    }
    else if (!shown && self->showsBuggyBadge)
    {
        ObjectHealthBadges_Remove(badges, reinterpret_cast<Object*>(entity));
        self->showsBuggyBadge = 0;
    }
}

// 0x8248EAB0
static void entityStrategyPolice_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                       GameWorld* world)
{
    PoliceStrategy* const self = Self(object);
    TargetBox* const target = world->level->policeTarget;
    UpdateBadge(self);
    actorMind_SetTarget(mind, target, 0);

    bool ready = true; // the target isn't an actor that is down or dizzy
    bool close = false;
    if (target)
    {
        if (!target->kind)
        {
            const ActorBody* const targetBody = target->entity->body;
            ready = !Flag(targetBody, kActorBodyFlagIsInKnockDown) && !Flag(targetBody, kActorBodyFlagIsDizzy);
        }
        close = DistanceSq(entity->position, target->shape.base) < self->engageRange * self->engageRange;
    }
    if (self->contactState != kActorStrategyNull)
    {
        actorStrategy_SetState(self, self->contactState);
        self->contactState = kActorStrategyNull;
    }
    switch (self->currentStrategy)
    {
    case kActorStrategyFar:
        if (close)
        {
            actorStrategy_SetState(self, kActorStrategyApproach);
            break;
        }
        self->patrolTimeLeft -= entity->frameTime;
        if (self->patrolTimeLeft < 0.0f)
            actorStrategy_SetState(self, kActorStrategyWait);
        else if (!HasGoals(mind))
            actorStrategy_SetState(self, mind->lastGoalResult == kActorGoalFailed ? kActorStrategyWait : kActorStrategyFar);
        break;
    case kActorStrategyReturnToCourse:
        if (close)
            actorStrategy_SetState(self, kActorStrategyApproach);
        else if (!HasGoals(mind))
            actorStrategy_SetState(self, mind->lastGoalResult == 2 ? kActorStrategyFar : kActorStrategyReturnToCourse);
        break;
    case kActorStrategyWait:
        if (close)
            actorStrategy_SetState(self, kActorStrategyApproach);
        else if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    case kActorStrategyEmerge:
        if (!self->buggyEffectOver)
            break;
        if (self->fadeInTimeLeft != 0.0f)
            self->fadeInTimeLeft = std::max(self->fadeInTimeLeft - entity->frameTime, 0.0f);
        if (self->fadeInTimeLeft <= 0.0f)
        {
            SetAlpha(entity, 1.0f);
            actorStrategy_SetState(self, kActorStrategyReturnToCourse);
            break;
        }
        SetAlpha(entity, Math_Remap(self->fadeInTimeLeft, self->fadeInTime, 0.0f, 0.0f, 1.0f));
        entity->drawFlags |= kSeeThrough;
        break;
    case kActorStrategyApproach:
        if (!close)
            actorStrategy_SetState(self, kActorStrategyReturnToCourse);
        else if (!HasGoals(mind) || !ready)
            actorStrategy_SetState(self, kActorStrategyApproachWait);
        break;
    case kActorStrategyApproachWait:
        if (!HasGoals(mind))
            actorStrategy_SetState(self, ready ? kActorStrategyApproach : kActorStrategyApproachWait);
        break;
    case kActorStrategyAttackKnockDown:
        if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    case kActorStrategyCelebrate:
        if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyApproach);
        break;
    default:
        break;
    }
    banjoactorStrategy_Step(object, mind, body, entity, world);
}

// 0x8248FA30. Reports the crimes of what is in its box: a jinjo's, and a type 327's to the player.
static void entityStrategyPolice_WatchForCrimes(PoliceStrategy* self, Entity* entity)
{
    Entity* const player = World_GetLocalPlayerActor(entity->world);
    if (!player)
        return;
    EntityPhantom_Update(&self->watchBox, nullptr, nullptr);
    for (Entity** it = InlineArray_Begin<Entity*>(self->watchBox.entities);
         it < InlineArray_End<Entity*>(self->watchBox.entities); ++it)
    {
        Entity* const other = *it;
        void* const rigidBody = other->rigidBody;
        if (other->tag >= kFirstJinjoTag && other->tag <= kLastJinjoTag)
        {
            TargetBox* const box = other->targetBox;
            JinjoStatusMessage status{};
            WorldMessage_Init(&status, kMsgShowdownTownGetJinjoStatus);
            Send(other, &status);
            if (status.hasAnswered && status.status == 3)
                Entity_ReportCrime(kFirstCrime, player, nullptr, entity, box);
        }
        else if (other->tag == kJiggyTag)
        {
            if ((other->isHeld || (rigidBody && HavokEntity_HasProperty(rigidBody, kPropertyInContainer))) && player->targetBox)
                Entity_ReportCrime(kCrimeCarryingJiggy, player, nullptr, entity, player->targetBox);
        }
        else if (other != player && rigidBody && HavokEntity_HasProperty(rigidBody, kPropertyBuggy))
        {
            // The officer it helps has lost the target, so it lets go of it too.
            const Entity* const driver = other->driver;
            if (driver && driver != entity && driver == self->helpedOfficer && !Target(driver))
                DropTarget(entity->mind);
        }
    }
}

// 0x8248FC98. What its buggy ran into: the target ends the chase, a buggy nearer to the target has it wait.
static void entityStrategyPolice_CheckChaseContacts(PoliceStrategy* self)
{
    Entity* const buggy = self->entity->buggy;
    if (!Target(self->entity) || !buggy)
        return;
    const TargetBox* const box = Target(self->entity);
    for (const CollisionContact* contact = InlineArray_Begin<CollisionContact>(buggy->collisionInfo.contacts);
         contact < InlineArray_End<CollisionContact>(buggy->collisionInfo.contacts); ++contact)
    {
        const auto* const other = static_cast<const Entity*>(contact->otherEntity);
        Entity* const target = Target(self->entity)->entity;
        const Entity* vehicle = nullptr;
        if (Target(self->entity)->kind)
        {
            ContainerVehicleMessage message{};
            WorldMessage_Init(&message, kMsgGetContainerVehicle);
            Send(target, &message);
            vehicle = message.vehicle;
        }
        else
        {
            vehicle = target->ride;
        }
        if (other == target || (vehicle && other == vehicle))
        {
            self->contactState = kActorStrategyCelebrate;
        }
        else if (other && other->type == kPhysicsEntity &&
                 DistanceSq(buggy->position, box->shape.base) > DistanceSq(other->position, box->shape.base))
        {
            self->contactState = kActorStrategyApproachWait;
        }
    }
}

// 0x8248FE10. A buggy it ran into that goes the same way has it wait.
static void entityStrategyPolice_CheckPatrolContacts(PoliceStrategy* self)
{
    Entity* const buggy = self->entity->buggy;
    if (!buggy)
        return;
    for (const CollisionContact* contact = InlineArray_Begin<CollisionContact>(buggy->collisionInfo.contacts);
         contact < InlineArray_End<CollisionContact>(buggy->collisionInfo.contacts); ++contact)
    {
        const auto* const other = static_cast<const Entity*>(contact->otherEntity);
        if (other && other->type == kPhysicsEntity && avatar_YawDeltaToAvatar(buggy, other) <= entity_mind::kPi &&
            Dot3(entity_mind::Forward(buggy), entity_mind::Forward(other)) >= 0.0f)
        {
            self->contactState = kActorStrategyWait;
        }
    }
}

// 0x8248EEE0
static void entityStrategyPolice_LateStep(Object* object, ActorMind*, ActorBody*, Entity* entity, GameWorld*)
{
    PoliceStrategy* const self = Self(object);
    if (!entity->buggy)
    {
        Entity_RemoveWithChildren(entity, 0);
        return;
    }
    void* const rigidBody = entity->buggy->rigidBody;
    entityStrategyPolice_WatchForCrimes(self, entity);
    if (self->currentStrategy == kActorStrategyApproach)
    {
        if (!HavokEntity_PropertyValue(rigidBody, kPropertyDrivenFast))
            hkpWorldObject_AddProperty(rigidBody, kPropertyDrivenFast, 1);
        entityStrategyPolice_CheckChaseContacts(self);
    }
    else if (self->currentStrategy == kActorStrategyFar)
    {
        entityStrategyPolice_CheckPatrolContacts(self);
    }
    // The property stays on for three steps.
    if (HavokEntity_PropertyValue(rigidBody, kPropertyDrivenFast) && ++self->chasePropertySteps > 2)
    {
        uint64_t removed = 0;
        hkpWorldObject_RemoveProperty(&removed, rigidBody, kPropertyDrivenFast);
        self->chasePropertySteps = 0;
    }
}

// 0x8248F980. Sets up the box it watches, its middle half a box ahead.
static void entityStrategyPolice_SetUpWatchBox(PoliceStrategy* self)
{
    const float size = self->watchBoxSize;
    const Vec4 offset{0.0f, 0.0f, size * 0.5f, 0.0f};
    EntityPhantom_SetUpBox(&self->watchBox, self->entity, size * 2.0f, size, size, &offset, nullptr, 0, 2);
    EntityPhantom_AddToWorld(&self->watchBox);
}

// 0x8248FFF0. Whether it takes notice of the crime: its own report, or one it sees or hears.
static bool entityStrategyPolice_CanNoticeCrime(const PoliceStrategy* self,
                                                              const WorldMessageRespondToCrime* crime)
{
    constexpr float kHalfView = 1.4835299f; // flt_82109EE4, 85 degrees
    const Entity* const entity = self->entity;
    if (crime->officer == entity)
        return true;
    const float radiusSq = self->searchRadius * self->searchRadius;
    const Vec4 delta = Sub(crime->offender->position, entity->position);
    const float distanceSq = Dot3(delta, delta);
    if (distanceSq > radiusSq)
        return false;
    // The way there isn't normalized, so past a metre or so anything ahead of it is in view.
    return Dot3(entity_mind::Forward(entity), delta) >= Math_PolynomialCos(kHalfView) || distanceSq < radiusSq * 0.5f;
}

// 0x8248EFD0
static void entityStrategyPolice_HandleMessage(Object* object, void* message)
{
    PoliceStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    banjoactorStrategy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
    {
        const Vec4 position = entity->position;
        const Vec4 rotation = entity->rotation;
        Object* const created = World_CreateObjectWithRotation(entity->world, &self->buggyAsset, &position, &rotation);
        entity->buggy = reinterpret_cast<Entity*>(created);
        if (created)
            Buggy(entity)->intendedDriver = entity;
        entityStrategyPolice_SetUpWatchBox(self);

        SpeedLimitMessage limit;
        WorldMessage_Init(&limit, kMsgShowdownTownGetSpeedLimit);
        limit.speedLimit = -1.0f;
        WorldMessages_Post(static_cast<const WorldMessageWorld*>(message)->world, &limit);
        self->speedLimit = limit.speedLimit == -1.0f ? 30.0f : limit.speedLimit;
        break;
    }
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        EntityPhantom_DropEntity(&self->watchBox, removed);
        if (static_cast<const void*>(self->helpedOfficer) == removed)
        {
            self->helpedOfficer = nullptr;
            ClearFlag(entity->body, kActorBodyFlagIsHelpingOfficerInTrouble);
        }
        if (static_cast<const void*>(entity) == removed)
            EntityPhantom_TearDown(&self->watchBox);
        break;
    }
    case kObjMsgSceneBegin:
        if (Flag(entity->body, kActorBodyFlagIsPoliceSergeant) && entity->buggy)
            Buggy(entity)->canFire = 1;
        break;
    case kObjMsgSceneEnd:
        StopSiren(self);
        if (entity->buggy)
        {
            Entity_RemoveWithChildren(entity->buggy, 0);
            entity->buggy = nullptr;
        }
        break;
    case kObjMsgSceneTargetRemoved:
    {
        TargetBox* const target = Target(entity);
        if (!target || static_cast<const WorldMessageTargetRemoved*>(message)->target != target)
            break;
        DropTarget(entity->mind);
        if (const Entity* const player = World_GetLocalPlayerActor(entity->world))
            actorMind_SetTarget(entity->mind, Target(player), 0);
        break;
    }
    case kObjMsgEffectGenerateDone:
        if (self->currentStrategy == kActorStrategyEmerge && entity->buggy &&
            static_cast<const WorldMessageObject*>(message)->object == entity->buggy)
        {
            self->buggyEffectOver = 1;
        }
        break;
    case kMsgBanjoActorRespondToCrime:
    {
        auto* const crime = static_cast<WorldMessageRespondToCrime*>(message);
        if (!entityStrategyPolice_CanNoticeCrime(self, crime))
            break;
        self->helpedOfficer = nullptr;
        ClearFlag(entity->body, kActorBodyFlagIsHelpingOfficerInTrouble);
        float time = 0.0f;
        if (crime->crime >= kFirstCrime && crime->crime <= kLastCrime)
            time = self->chaseTimes[crime->crime - kFirstCrime];
        crime->wasTaken = 1;
        crime->duration = std::max(time, crime->duration);
        break;
    }
    case kMsgJiggyDisintegrate:
    {
        const auto* const jiggy = static_cast<const Entity*>(static_cast<const WorldMessageObject*>(message)->object);
        if (jiggy->targetBox != Target(entity))
            break;
        DropTarget(entity->mind);
        actorStrategy_SetState(self, kActorStrategyReturnToCourse);
        break;
    }
    case kObjMsgBanjoShowdownTownPikeletBribed:
        DropTarget(entity->mind);
        actorStrategy_SetState(self, kActorStrategyReturnToCourse);
        break;
    default:
        break;
    }
}

// 0x82490168. Turns its buggy's light and siren on or off.
static void entityStrategyPolice_SetSiren(PoliceStrategy* self, Entity* buggy, int32_t on)
{
    constexpr int32_t kSirenIndex = 4;
    if (on == self->hasSirenOn)
        return;
    if (buggy)
        ModelObjectValues_Set(&gruntbot::Model(buggy)->objectValues, 0, on ? 1 : 0);
    if (!on)
    {
        self->helpedOfficer = nullptr;
        StopSiren(self);
    }
    else if (buggy && self->sirenCue && !AudioEmitter_IsPlaying(&self->sirenSound))
    {
        AudioEmitter_PlayCue(&buggy->world->audioWorkspace, &self->sirenSound, &self->sirenCue, buggy, kSirenIndex, nullptr, nullptr,
                             1.0f);
    }
    self->hasSirenOn = on;
}

// 0x82490250. A free place by the end of the segment it's on, or of the next once it's near.
static Vec4 entityStrategyPolice_FindPatrolPoint(const ActorMind* mind, Entity* entity)
{
    constexpr float kNearSq = 100.0f;
    constexpr float kRoom = 8.0f;
    constexpr uint32_t kMask = 9;
    const WorldPathSegment* const segment = mind->pathFollower->segment;
    Vec4 point = segment->endPoint->position;
    if (segment->next && DistanceSq(entity->position, point) < kNearSq)
        point = segment->next->endPoint->position;
    Vec4 found;
    const bool free = MindNavigation_FindFreePlace(
        entity, nullptr, &point, MindNavigation_Context(entity->world->navigation.setup, entity), kRoom, kRoom, 0.0f,
        nullptr, 0, kMask, 1, &found);
    return free ? found : point;
}

// Port-only: puts it on the segment of its path whose end is nearest.
static void JoinNearestSegment(const ActorMind* mind, const Entity* entity)
{
    const WorldPath* const path = mind->path;
    WorldPathSegment** const begin = InlineArray_Begin<WorldPathSegment*>(path->segments);
    WorldPathSegment** const end = InlineArray_End<WorldPathSegment*>(path->segments);
    if (begin >= end)
        return;
    WorldPathSegment* const segment = *std::min_element(begin, end, [entity](const auto* a, const auto* b) {
        return DistanceSq(entity->position, a->endPoint->position) < DistanceSq(entity->position, b->endPoint->position);
    });
    for (WorldPathFollower** it = InlineArray_Begin<WorldPathFollower*>(path->followers);
         it < InlineArray_End<WorldPathFollower*>(path->followers); ++it)
    {
        WorldPathFollower* const block = *it;
        if (block->entity != entity)
            continue;
        block->hasStarted = 1;
        block->lastFoundSegment = segment;
        block->segment = segment;
        block->aimFraction = 0.999f;
        block->aimSegment = segment;
        block->distance = segment->startDistance;
        block->aimPoint = segment->endPoint->position;
        return;
    }
}

// 0x8248F388
static void entityStrategyPolice_OnEnter(Object* object, int32_t state, int32_t old)
{
    PoliceStrategy* const self = Self(object);
    ActorMind* const mind = Mind(self);
    Entity* const entity = mind->entity;
    AvatarBuggy* const buggy = Buggy(entity);
    const TargetBox* const target = mind->target;
    const bool sergeant = Flag(self->entity->body, kActorBodyFlagIsPoliceSergeant);
    switch (state)
    {
    case kActorStrategyFar:
        if (self->patrolTimeLeft <= 0.0f)
            self->patrolTimeLeft = RandomBetween(self->minPatrolTime, self->maxPatrolTime);
        SetDestination(mind, entityStrategyPolice_FindPatrolPoint(mind, entity));
        PlayAction(mind, "patrol");
        entityStrategyPolice_SetSiren(self, buggy, 0);
        if (buggy)
            buggy->checksStuck = 1;
        break;
    case kActorStrategyReturnToCourse:
        if (mind->path)
            JoinNearestSegment(mind, entity);
        PlayAction(mind, "returntopatrol");
        entityStrategyPolice_SetSiren(self, buggy, 0);
        if (buggy)
            buggy->checksStuck = 1;
        break;
    case kActorStrategyWait:
        PlayAction(mind, "wait");
        entityStrategyPolice_SetSiren(self, buggy, 0);
        break;
    case kActorStrategyEmerge:
        PlayAction(mind, "emerge");
        SetAlpha(entity, 0.0f);
        self->buggyEffectOver = 0;
        self->fadeInTime = 1.5f;
        self->fadeInTimeLeft = 1.5f;
        entityStrategyPolice_SetSiren(self, buggy, 0);
        break;
    case kActorStrategyApproach:
        if (target)
        {
            PlayAction(mind, sergeant ? "approachsergeant" : "approach");
            if (sergeant && buggy && buggy->canFire)
                buggy->wantsToFire = 1;
            entityStrategyPolice_SetSiren(self, buggy, 1);
        }
        if (buggy)
            buggy->ramStrength = self->ramStrength;
        break;
    case kActorStrategyApproachWait:
        if (buggy && buggy->canFire)
            buggy->wantsToFire = sergeant;
        if (target && Dot3(entity_mind::Forward(entity), Sub(target->shape.base, entity->position)) < 0.0f)
        {
            PlayAction(mind, "approachwaitnoreverse");
            break;
        }
        entityStrategyPolice_SetSiren(self, buggy, 1);
        PlayAction(mind, "approachwait");
        break;
    case kActorStrategyAttackKnockDown:
        PlayAction(mind, "attack");
        break;
    case kActorStrategyCelebrate:
        PlayAction(mind, "celebrate");
        entityStrategyPolice_SetSiren(self, buggy, 1);
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x8248F8D0
static void entityStrategyPolice_OnLeave(Object* object, int32_t old, int32_t)
{
    PoliceStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    AvatarBuggy* const buggy = Buggy(entity);
    if (buggy)
        buggy->checksStuck = 0;
    switch (old)
    {
    case kActorStrategyApproach:
    case kActorStrategyApproachWait:
        if (!buggy)
            break;
        if (buggy->canFire)
            buggy->wantsToFire = 0;
        buggy->ramStrength = 0.0f;
        break;
    case kActorStrategyEmerge:
        SetAlpha(entity, 1.0f);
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

// 0x821F4DD0
const ObjectClass* EntityStrategyPolice_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyPolice_GetSize, entityStrategyPolice_Init, entityStrategyPolice_Destroy,
         entityStrategyPolice_HandleMessage, nullptr},
        entityStrategyPolice_Step,
        entityStrategyPolice_LateStep,
        entityStrategyPolice_OnEnter,
        entityStrategyPolice_OnLeave};
    return &objectClass;
}
