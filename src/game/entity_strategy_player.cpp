#include <algorithm>
#include <iterator>

#include "core/string_util.h"
#include "game/actor_drone.h"
#include "game/avatar_projectile.h"
#include "game/camera_modes.h"
#include "game/challenges.h"
#include "game/entity_math.h"
#include "game/entity_mind_common.h"
#include "game/entity_mind_navigation.h"
#include "game/entity_states.h"
#include "game/entity_strategy_townsfolk.h"
#include "game/game_mode.h"
#include "game/level_shapes.h"
#include "game/multiplayer.h"
#include "game/player_camera.h"
#include "game/profiles.h"
#include "game/ui.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_query.h"

using namespace entity_strategy;
using actor_state::ClearFlag;
using actor_state::Flag;
using actor_state::Sample;
using actor_state::SetFlag;

// entityStrategyPlayer: the player's character standing idle, and walking up to whoever they talk to.
namespace
{
constexpr int32_t kMsgActorUpgradeReceived = 178; // objMsgId_Banjo_Actor_UpgradeReceived
constexpr int32_t kModeWalking = 2;               // body modes, as its bodyMode
constexpr int32_t kFirstWaterMode = 3;
constexpr int32_t kLastWaterMode = 4;
constexpr float kDialogTime = 60.0f;

struct PlayerStrategy : BanjoActorStrategy // 256 bytes on the Xbox
{
    alignas(16) Vec4 talkTargetPosition; // 0xA0, where whoever it talks to is
    Vec4 talkPosition;                   // 0xB0, and where it stands to talk
    Entity* talkCandidate;               // 0xC0, who it could talk to
    uint8_t hidesPrompt;                 // 0xC4, these three as they answered, set for no prompt
    uint8_t talksInPlace;                // 0xC5, set to talk from where it is
    uint8_t isWayClear;                  // 0xC6, set once nothing is in the way to them
    uint8_t hasTalkPosition;             // 0xC7, set when talkPosition was found
    float talkAngle;                     // 0xC8, the angle to talk to them from, or below 0 for their front
    Entity* previousCandidate;           // 0xCC, talkCandidate of the step before
    Entity* talkTarget;                  // 0xD0, who it talks to
    float talkWalkTimeLeft;              // 0xD4, how long it may still take to get to talkPosition
    uint8_t unkD8[8];
    uint8_t hasEdgeIdle;      // 0xE0, set when its mind has an "idle_edge"
    uint8_t hasWetIdle;       // 0xE1, and an "idle_wet"
    uint8_t canSummonVehicle; // 0xE2, set when its body has state 126
    uint8_t unkE3[2];
    uint8_t blocksPause;         // 0xE5, set while it's counted in g_pauseBlockCount
    uint8_t standsAtEdge;        // 0xE6, set while it stands at an edge
    float edgeCheckDelay;        // 0xE8, the time until it looks for one again
    float wetTimeLeft;           // 0xEC, how long it stays wet
    float standingTime;          // 0xF0, how long it has been standing
    float summonHintDelay;       // 0xF4, the time on foot until summonHintDialog
    int32_t summonHintDone;      // 0xF8, set once summonHintDialog is over with
    AssetId summonHintDialog;    // 0xFC, a dialog about its state 126
};

struct PlayerParams : BanjoActorStrategyParams
{
    AssetId summonHintDialog; // 0x278
};
static_assert(sizeof(PlayerParams) == 0x27C);

struct PortalProximityMessage : WorldMessage // objMsgId_Avatar_PortalProximity
{
    int32_t mayEnter; // 0x04, set by an actor that may go through
    Entity* actor;    // 0x08, the actor
};
struct MoodReactionMessage : WorldMessage // objMsgId_Actor_MoodReaction, 16 bytes on the Xbox
{
    int32_t mood; // 0x04, 2 for a win and 3 for a loss
    int32_t unk08;
    int32_t actsOut; // 0x0C, set to act it out
};
struct UpgradeReceivedMessage : WorldMessage // objMsgId_Banjo_Actor_UpgradeReceived
{
    uint32_t upgrade; // 0x04, 0 speed, 1 stamina and 2 strength
};
struct PlayerTalkToNPCMessage : WorldMessage // objMsgId_Director_PlayerTalkToNPC, 12 bytes on the Xbox
{
    int32_t objectType; // 0x04, the object type of who they talk to
    Profile* player;    // 0x08, the player; the queue keeps its low 32 bits, which are only compared
};

PlayerStrategy* Self(Object* object)
{
    return static_cast<PlayerStrategy*>(object);
}

bool InWater(const ActorBody* body)
{
    return body->bodyMode >= kFirstWaterMode && body->bodyMode <= kLastWaterMode;
}

// Whether the player's camera is left alone, or there is none.
bool IsCameraFree(const Entity* entity)
{
    return !entity->camera || !camera_modes::HoldsView(entity->camera);
}

// Whether it may act: not busy with its noInputTime, nor kept from it by its two counters.
bool IsReady(const ActorBody* body)
{
    return !body->noInputThisStep && !body->noInputCount && body->noInputTime <= 0.0f;
}

void ResetPad(const Entity* entity)
{
    if (entity->pad)
        entity->pad->reset(entity->pad);
}

// Has the base play the mind's named action.
void PlayScripted(Object* object, const char* name)
{
    WorldMessageScriptedAction action{};
    WorldMessage_Init(&action, kObjMsgActorScriptedActionBegin);
    String_CopyTruncated(reinterpret_cast<char*>(action.actionName), sizeof(action.actionName), name);
    banjoactorStrategy_HandleMessage(object, &action);
}
} // namespace

// 0x8248DD78. Whether it has stood long enough to idle: 15 seconds, 3 at an edge or half as many when wet.
static bool entityStrategyPlayer_HasStoodLongEnough(PlayerStrategy* self, const Entity* entity, const ActorBody* body)
{
    constexpr int32_t kNoIdleFlags[] = {kActorBodyFlagIsCarrying, kActorBodyFlagIsWaterBased,
                                        kActorBodyFlagIsInVehicle}; // 0x82124A78
    if (body->physicsKind == 1)
        return false;
    if (self->talkCandidate || !IsReady(body) || !IsCameraFree(entity) ||
        std::any_of(std::begin(kNoIdleFlags), std::end(kNoIdleFlags),
                    [body](int32_t flag) { return Flag(body, static_cast<uint32_t>(flag)); }) ||
        !Flag(body, kActorBodyFlagIsStanding))
    {
        self->standingTime = 0.0f;
        return false;
    }
    const float wait = self->wetTimeLeft > 0.0f ? 1.5f : self->standsAtEdge ? 3.0f : 15.0f;
    self->standingTime += entity->frameTime;
    return self->standingTime >= wait;
}

// 0x8248DEA0. Whether the player does something: the left stick, a button, a trigger or the camera.
static bool entityStrategyPlayer_HasPlayerInput(const Entity* entity)
{
    constexpr float kAtRestSq = 0.010000001f;
    const PadSample& sample = Sample(entity->pad);
    return !(sample.leftY * sample.leftY + sample.leftX * sample.leftX < kAtRestSq) || sample.buttons ||
           !(sample.leftTrigger <= 0.0f) || !(sample.rightTrigger <= 0.0f) || !IsCameraFree(entity);
}

// 0x8248E1A8. Whether it's free to talk to someone.
static bool entityStrategyPlayer_CanTalk(const Entity* entity, const ActorBody* body)
{
    constexpr int32_t kCanNotTalkFlags[] = {kActorBodyFlagIsDizzy, kActorBodyFlagIsEditingVehicle,
                                            kActorBodyFlagIsGrabbingLedge, kActorBodyFlagIsOnTightRope,
                                            kActorBodyFlagWrenchItActive}; // 0x82124A84
    constexpr float kFloorHeight = 0.15000001f;
    if (actorBody_HasAnyFlag(body, kCanNotTalkFlags, static_cast<int32_t>(std::size(kCanNotTalkFlags))) ||
        !IsReady(body) || entity->ride)
    {
        return false;
    }
    if (entity->nearBoltHead && entity->nearBoltHead == entity->seenBoltHead)
        return false;
    const ActorWrenchCarry* const holder = body->capsule ? body->capsule->carry : nullptr;
    if (holder && holder->spring && !holder->letsGo && holder->heldBody)
        return false;
    if (body->health == 0.0f && body->maxHealth != 0.0f)
        return false;
    if (!actorBody_IsNearFloor(body, kFloorHeight) && !Flag(body, kActorBodyFlagIsWaterBased))
        return false;
    return IsCameraFree(entity);
}

// 0x8248E318. Finds it a free place to talk from, by whoever it could talk to; whether there is one.
static bool entityStrategyPlayer_FindTalkPosition(const PlayerStrategy* self, Entity* entity, const ActorBody* body,
                                                     Vec4* out)
{
    constexpr float kApart = 2.5f;
    const NavigationSetup* const setup = entity->world->navigation.setup;
    if (!setup || !entity->navigation || !entity->navigation->holder || !entity->navigation->holder->agent)
        return false;
    const Entity* const other = self->talkCandidate;
    const Vec4 direction = self->talkAngle >= 0.0f ? Vector3_MoveAlongYaw(Vec4{}, self->talkAngle, 1.0f)
                                               : entity_mind::Forward(other);
    const float distance = other->modelScale * other->capsuleRadius * other->scaleZ + Radius(body->entity) + kApart;
    const Vec4 point = AddScaled(other->position, direction, distance);
    return MindNavigation_FindFreePlace(entity, nullptr, &point, MindNavigation_Context(setup, entity), -1.0f, -1.0f,
                                         0.0f, nullptr, 0, 0, 1, out) != 0;
}

// 0x8248DF68. Looks for someone to talk to and has them prompt; whether the player starts talking.
static bool entityStrategyPlayer_LookForTalk(PlayerStrategy* self, Entity* entity, ActorBody* body)
{
    constexpr float kTalkRadius = 6.0f;
    constexpr float kTalkView = 2.0943952f; // 120 degrees
    constexpr int32_t kGridTypeTalks = 5;
    constexpr int32_t kTalkIndicator = 117;
    constexpr uint32_t kTalkButton = 0x4000; // X
    GameWorld* const world = entity->world;
    PitStopGarage* const garage = world->level->garage;
    if (garage && Garage_IncludesPlayer(garage, entity->player))
        return false;
    if (!entityStrategyPlayer_CanTalk(entity, body))
        return false;

    WorldMessagePlayerTalkToQuery query{};
    WorldMessage_Init(&query, kMsgActorPlayerTalkToQuery);
    query.asker = entity;
    query.maxAngle = kTalkView;
    const Vec4 position = entity->position;
    World_SendMessageInRadius(world, kTalkRadius, &query, &position, kGridTypeTalks);
    self->talkAngle = query.talkAngle;
    self->talkCandidate = query.answerer;
    self->talksInPlace = static_cast<uint8_t>(query.talksInPlace);
    self->hidesPrompt = static_cast<uint8_t>(query.hidesPrompt);
    if (!self->talkCandidate || !self->isWayClear)
        return false;

    WorldMessageNPCAccept accept{};
    WorldMessage_Init(&accept, kMsgActorNPCAccept);
    Send(self->talkCandidate, &accept);
    if (accept.hasChallengeBox && Flag(body, kActorBodyFlagIsStanding) && body->stateObject && entity->camera)
        entity->camera->forcedDistance = 20;
    entity->mind->focusEntity = accept.acceptedBy;
    if (!self->hidesPrompt)
        Entity_ShowIndicator(entity, kTalkIndicator, reinterpret_cast<Object*>(self->talkCandidate), nullptr, 0);
    if (!(Sample(entity->pad).pressed & kTalkButton))
        return false;

    body->noInputThisStep = 1;
    self->talkTargetPosition = self->talkCandidate->position;
    self->hasTalkPosition = entityStrategyPlayer_FindTalkPosition(self, entity, body, &self->talkPosition);
    self->talkTarget = self->talkCandidate;
    WorldMessageNPCPreTalkTo talk{};
    WorldMessage_Init(&talk, kMsgActorNPCPreTalkTo);
    talk.talker = entity;
    talk.facePoint = self->hasTalkPosition ? self->talkPosition : entity->position;
    Send(self->talkCandidate, &talk);
    actorStrategy_SetState(self, kActorStrategyTalking);
    return true;
}

// 0x8248E830. Once a minute on foot is over, tells the player about state 126 unless they have done it.
static void entityStrategyPlayer_UpdateSummonHint(PlayerStrategy* self, Entity* entity, const ActorBody* body,
                                                     GameWorld* world)
{
    constexpr uint32_t kFlagDone = 1452;
    constexpr uint32_t kFlagNeeded = 1699;
    if (self->summonHintDone)
        return;
    Profile* const player = entity->player;
    if (scene_control::HasFlag(player, kFlagDone))
    {
        self->summonHintDone = 1;
        return;
    }
    if (g_isOnline || !Entity_HasAbility(entity, 1) || !scene_control::HasFlag(player, kFlagNeeded))
        return;
    WorldLevel* const level = world->level;
    if (level->garage && Garage_IncludesPlayer(level->garage, player))
        return;
    if (!self->summonHintDialog || Dialog_IsLinePlaying(level->dialogQueue) || level->gameId)
        return;
    if (entity->ride || entity->boardingVehicle || Flag(body, kActorBodyFlagIsSummoningVehicle))
    {
        self->summonHintDelay = kDialogTime;
        return;
    }
    if (!CountDown(&self->summonHintDelay, entity->frameTime))
        return;
    Dialog_QueueAsset(level->dialogQueue, &self->summonHintDialog, nullptr, player, "", 1, nullptr, 0, nullptr, 0, 0, 0, 0);
    self->summonHintDone = 1;
}

// 0x8248D9E8
static void entityStrategyPlayer_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(PlayerStrategy);
    sizes->paramsSize = sizeof(PlayerParams);
}

// 0x8248DA90
static int32_t entityStrategyPlayer_Init(Object* object, const ObjCreateParams* objParams)
{
    constexpr int32_t kStateSummonVehicle = 126;
    PlayerStrategy* const self = Self(object);
    const ActorMind* const mind = Mind(self);
    self->hasEdgeIdle = actorMind_FindActionGoals(mind, "idle_edge") != nullptr;
    self->hasWetIdle = actorMind_FindActionGoals(mind, "idle_wet") != nullptr;
    const ActorBody* const body = self->entity->body;
    if (body->states.states && actorBody_FindState(&body->states, kStateSummonVehicle))
    {
        self->canSummonVehicle = 1;
        self->summonHintDialog = static_cast<const PlayerParams*>(objParams)->summonHintDialog;
        self->summonHintDelay = kDialogTime;
    }
    return 1;
}

// 0x8248DB40
static void entityStrategyPlayer_Destroy(Object* object)
{
    PlayerStrategy* const self = Self(object);
    if (!self->blocksPause)
        return;
    self->blocksPause = 0;
    --g_pauseBlockCount;
}

// Port-only: the talk begins once it's there, or after ten seconds.
static void BeginTalk(PlayerStrategy* self, Entity* entity, const ActorBody* body, GameWorld* world)
{
    Entity* const other = self->talkTarget;
    world->level->dialogQueue->levelLoadEntity = other;
    actorStrategy_SetState(self, kActorStrategyInteractive);
    if (!other || !entityStrategyPlayer_CanTalk(entity, body))
        return;
    PlayerTalkToNPCMessage event;
    WorldMessage_Init(&event, kObjMsgDirectorPlayerTalkToNPC);
    event.player = entity->player;
    event.objectType = other->tag;
    ScriptEvents_Add(&world->scriptEvents, &event, nullptr, 0.0f, 0.0f);
    WorldMessage talk;
    WorldMessage_Init(&talk, kMsgActorNPCTalkTo);
    Send(other, &talk);
}

// 0x821C4E18. The strategy's step.
static void Character_SelectIdleAnim(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                     GameWorld* world)
{
    constexpr float kWetTime = 5.0f;
    PlayerStrategy* const self = Self(object);
    const int32_t state = self->currentStrategy;
    banjoactorStrategy_Step(object, mind, body, entity, world);
    if (self->hasWetIdle)
    {
        if (InWater(body))
            self->wetTimeLeft = kWetTime;
        else if (Entity_IsGroupReleased(self->entity))
            CountDown(&self->wetTimeLeft, entity->frameTime);
    }
    switch (state)
    {
    case kActorStrategyIdle:
        entityStrategyPlayer_UpdateSummonHint(self, entity, body, world);
        if (entityStrategyPlayer_HasPlayerInput(entity))
        {
            actorStrategy_SetState(self, kActorStrategyInteractive);
        }
        else if (!HasGoals(mind))
        {
            const char* name = self->standsAtEdge ? "idle_edge" : "idle";
            if (self->wetTimeLeft > 0.0f)
            {
                self->wetTimeLeft = 0.0f;
                name = "idle_wet";
            }
            PlayAction(mind, name);
        }
        break;
    case kActorStrategyInteractive:
        entityStrategyPlayer_UpdateSummonHint(self, entity, body, world);
        if (!entityStrategyPlayer_LookForTalk(self, entity, body) &&
            entityStrategyPlayer_HasStoodLongEnough(self, entity, body))
        {
            actorStrategy_SetState(self, kActorStrategyIdle);
        }
        break;
    case kActorStrategyScriptedAction:
        ResetPad(entity);
        break;
    case kActorStrategyTalking:
        ResetPad(entity);
        if (!HasGoals(mind) || !self->talkTarget || CountDown(&self->talkWalkTimeLeft, entity->frameTime))
            BeginTalk(self, entity, body, world);
        break;
    default:
        break;
    }
    self->previousCandidate = self->talkCandidate;
    self->talkCandidate = nullptr;
}

// 0x8248E538. Sees whether nothing is between the middles of the two.
static void entityStrategyPlayer_CheckWayToCandidate(PlayerStrategy* self, Entity* entity, GameWorld* world)
{
    constexpr float kRadius = 0.3f;
    constexpr uint32_t kMask = 4;
    const auto middle = [](const Entity* of) {
        return TransformPoint(AddScaled(of->localBoxMin, Sub(of->localBoxMax, of->localBoxMin), 0.5f), of->transform);
    };
    const Vec4 from = middle(entity);
    Vec4 to = middle(self->previousCandidate);
    projectile::Query query(world);
    query.Ignore(self->previousCandidate);
    query.Ignore(entity);
    if (WorldQuery_SphereCast(query.entry, &from, &to, kRadius, kMask, 0, 1, 0) != 1)
        self->isWayClear = 1;
}

// 0x8248E6A0. Whether there's a drop of ten metres just in front of it.
static bool entityStrategyPlayer_IsAtEdge(Entity* entity, GameWorld* world)
{
    constexpr uint32_t kMask = 4;
    constexpr float kDrop = 10.0f;
    Vec4 from = entity->position;
    from.y += Height(entity) * 0.5f;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    Vec4 to = Vector3_MoveAlongYaw(from, angles[1], Radius(entity));
    {
        projectile::Query ahead(world);
        ahead.Ignore(entity);
        if (WorldQuery_CastRay(ahead.entry, &from, &to, kMask, 1, 0) == 1)
            return false;
    }
    from = to;
    to.y -= kDrop;
    projectile::Query below(world);
    below.Ignore(entity);
    return WorldQuery_CastRay(below.entry, &from, &to, kMask, 1, 0) != 1;
}

// 0x82274238
static void entityStrategyPlayer_LateStep(Object* object, ActorMind*, ActorBody* body, Entity* entity,
                                       GameWorld* world)
{
    constexpr float kEdgeTime = 2.0f;
    PlayerStrategy* const self = Self(object);
    self->isWayClear = 0;
    if (self->previousCandidate)
    {
        entityStrategyPlayer_CheckWayToCandidate(self, entity, world);
        self->previousCandidate = nullptr;
    }
    if (!self->hasEdgeIdle)
        return;
    if (!Flag(body, kActorBodyFlagIsStanding) || body->bodyMode != kModeWalking)
    {
        self->standsAtEdge = 0;
        return;
    }
    self->edgeCheckDelay -= entity->frameTime;
    if (self->edgeCheckDelay <= 0.0f)
    {
        self->edgeCheckDelay += kEdgeTime;
        self->standsAtEdge = entityStrategyPlayer_IsAtEdge(entity, world);
    }
}

// 0x82254A78
static void entityStrategyPlayer_HandleMessage(Object* object, void* message)
{
    PlayerStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    const ActorBody* const body = entity->body;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kVehicleMsgPortalProximity:
        if ((entity->ride || !body->noCollisionCount) && (body->health != 0.0f || body->maxHealth == 0.0f) && IsReady(body))
        {
            auto* const portal = static_cast<PortalProximityMessage*>(message);
            portal->actor = entity;
            portal->mayEnter = 1;
        }
        break;
    case kMsgActorMoodReaction:
    {
        const auto* const mood = static_cast<const MoodReactionMessage*>(message);
        if (!self->canSummonVehicle || Flag(body, kActorBodyFlagIsInVehicle) || !mood->actsOut || InWater(body))
            break;
        if (mood->mood != 2 && mood->mood != 3)
            return;
        PlayScripted(object, mood->mood == 2 ? "challenge_win" : "challenge_lose");
        break;
    }
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        for (Entity** const held : {&self->talkCandidate, &self->previousCandidate, &self->talkTarget})
        {
            if (removed == static_cast<const void*>(*held))
                *held = nullptr;
        }
        break;
    }
    case kMsgActorUpgradeReceived:
    {
        constexpr const char* kActions[] = {"upgrade_speed", "upgrade_stamina", "upgrade_strength"};
        const uint32_t upgrade = static_cast<const UpgradeReceivedMessage*>(message)->upgrade;
        if (upgrade >= std::size(kActions))
            return;
        PlayScripted(object, kActions[upgrade]);
        break;
    }
    default:
        break;
    }
    banjoactorStrategy_HandleMessage(object, message);
}

// Port-only: queues the goals that take it to where it talks from, then face it to who it talks to.
static void WalkToTalk(PlayerStrategy* self, ActorMind* mind, const ActorBody* body)
{
    ++mind->destinationIndex;
    SetDestination(mind, self->talkPosition);
    ActorGoal* const go =
        actorMind_AppendGoal(mind, body->bodyMode == kLastWaterMode ? kActorGoalSwimToDestination
                                                                  : kActorGoalWalkToDestination);
    ActorGoal_Param<int32_t>(go, 0x30) = 1;
    ActorGoal_Param<float>(go, 0x18) = 1.0f;
    ActorGoal_Param<float>(go, 0x1C) = 1.0f;
    ActorGoal_Param<float>(go, 0x20) = 0.5f;
    ActorGoal_Param<float>(go, 0x24) = 5.0f;
    ActorGoal_Param<float>(go, 0x38) = 2.0f;
    ActorGoal_Param<float>(go, 0x3C) = 1.0f;
    ActorGoal_Param<float>(go, 0x40) = 5.0f;
    ActorGoal_Param<float>(go, 0x44) = 2.5f;
    ActorGoal_Param<float>(go, 0x48) = 5.0f;
    ActorGoal_Param<float>(go, 0x54) = 0.2f;
    ActorGoal_Param<float>(go, 0x58) = 0.2f;
    ActorGoal_Param<float>(go, 0x5C) = 0.3f;
    actorMind_AppendGoal(mind, kActorGoalPopDestinationPosition);
    ActorGoal_Param<float>(actorMind_AppendGoal(mind, kActorGoalTurnToFaceDestination), 0x18) = 5.0f;
}

// 0x8248DB70
static void entityStrategyPlayer_OnEnter(Object* object, int32_t state, int32_t old)
{
    constexpr float kGetThereTime = 10.0f;
    PlayerStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    ActorMind* const mind = entity->mind;
    if (state == kActorStrategyExitExclusionRegion)
    {
        ++self->busyCount;
        return;
    }
    if (state == kActorStrategyInteractive)
    {
        self->standingTime = 0.0f;
        actorMind_AppendGoal(mind, kActorGoalInteractive);
    }
    else if (state == kActorStrategyTalking)
    {
        ActorBody* const body = entity->body;
        actorBody_AddInvulnerability(body, 63);
        ++body->noSlideCount;
        body->slideRestarted = 1;
        body->slideAmount = 0.0f;
        actorBody_ApplySlideAmount(body);
        SetDestination(mind, self->talkTargetPosition);
        SetFlag(body, kActorBodyFlagForceWalkQueryStandState);
        if (self->hasTalkPosition && !self->talksInPlace)
            WalkToTalk(self, mind, body);
        self->talkWalkTimeLeft = kGetThereTime;
        ++entity->world->scriptRequests.holdCount;
    }
    actorStrategy_OnEnter(object, state, old);
}

// 0x821C4D80
static void entityStrategyPlayer_OnLeave(Object* object, int32_t old, int32_t)
{
    PlayerStrategy* const self = Self(object);
    switch (old)
    {
    case kActorStrategyTalking:
    {
        Entity* const entity = self->entity;
        ActorBody* const body = entity->body;
        actorBody_RemoveInvulnerability(body, 63);
        --body->noSlideCount;
        ClearFlag(body, kActorBodyFlagForceWalkQueryStandState);
        self->talkTarget = nullptr;
        --entity->world->scriptRequests.holdCount;
        break;
    }
    case kActorStrategyDying:
    case kActorStrategyExitExclusionRegion:
    case kActorStrategyStall:
        --self->busyCount;
        break;
    default:
        break;
    }
}

// 0x8248DA00
const ObjectClass* EntityStrategyPlayer_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyPlayer_GetSize, entityStrategyPlayer_Init, entityStrategyPlayer_Destroy,
         entityStrategyPlayer_HandleMessage, nullptr},
        Character_SelectIdleAnim,
        entityStrategyPlayer_LateStep,
        entityStrategyPlayer_OnEnter,
        entityStrategyPlayer_OnLeave};
    return &objectClass;
}
