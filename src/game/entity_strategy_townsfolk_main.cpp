#include <algorithm>
#include <cstring>
#include <iterator>

#include "core/block_pool.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/string_util.h"
#include "game/anim_events.h"
#include "game/entity_math.h"
#include "game/entity_mind_common.h"
#include "game/entity_strategy_townsfolk_common.h"
#include "game/level_elements.h"
#include "game/object_grid.h"
#include "game/script_conditions.h"
#include "game/ui.h"

using namespace entity_strategy;
using actor_state::Flag;

// entityStrategyTownsfolk: walks from spot to spot, meets others there and talks.
namespace
{
constexpr int32_t kEntityGridType = 1;
constexpr int32_t kNoDialog = -1;
constexpr int32_t kNoOne = -1;
constexpr int32_t kNoDialogs = 4; // the index of a dialog it has none for

struct TownsfolkParams : BanjoActorStrategyParams
{
    float spotSearchRadius;      // 0x278
    float firstKindSearchRadius; // 0x27C
    float spotSearchHeight;      // 0x280
    float spotSearchForward;     // 0x284
    float minSpotWeight;         // 0x288
    int32_t goesToFullSpots;     // 0x28C
    float stopDistance;          // 0x290
    float slowDistance;          // 0x294
    float idleChance;            // 0x298
    float thinksPerSecond;       // 0x29C, how often a second it thinks of something else to do
    float startChangeChance;     // 0x2A0
    float changeChanceStep;      // 0x2A4
    float talkChance;            // 0x2A8
    float talkRange;             // 0x2AC
    int32_t meetingCapacity;     // 0x2B0
    float attractRange;          // 0x2B4
    float attractedChance;       // 0x2B8
    float meetingEndChance;      // 0x2BC
    float meetingWaitTime;       // 0x2C0
    float maxListenDelay;        // 0x2C4
    float listenTurnTime;                // 0x2C8
    float meetingDistance;       // 0x2CC
    float meetingRadius;         // 0x2D0
    AssetId dialogs[6];          // 0x2D4
};
static_assert(sizeof(TownsfolkParams) == 0x2EC);

struct SpotRegionSearch // what the grid query for its region gets
{
    const LevelElementFillerRegionEntry* region; // 0x00, the region found
    Vec4 point;                   // 0x10, the point it's to hold
};

TownsfolkStrategy* Self(Object* object)
{
    return static_cast<TownsfolkStrategy*>(object);
}

void Explore(TownsfolkStrategy* self)
{
    actorStrategy_SetState(self, kActorStrategyExplore);
}

void ForgetSpots(TownsfolkStrategy* self)
{
    std::fill(std::begin(self->recentSpots), std::end(self->recentSpots), nullptr);
    self->nextRecentSpot = 0;
}

float SpotSize(const TownsfolkSpot* spot)
{
    return std::max(spot->width, spot->depth);
}

// Whether it's in the middle of something a meeting doesn't take it from.
bool IsBusy(const TownsfolkStrategy* self)
{
    switch (self->currentStrategy)
    {
    case kActorStrategyEvadeVehicle:
        return HasGoals(Mind(self));
    case kActorStrategyKnockedDown:
    case kActorStrategyListen:
    case kActorStrategyNear:
    case kActorStrategySit:
    case kActorStrategyTalking:
        return true;
    default:
        return false;
    }
}

// Lets what the spot is on move again.
void ReleaseSpotPart(TownsfolkSpot* spot, Entity* entity)
{
    if (!spot || !spot->isMade || !spot->locator || !spot->follow)
        return;
    *static_cast<TownsfolkSpotMotion*>(
        InlineArray_Push(&entity->world->level->townsfolkSpots.queuedMotions)) = TownsfolkSpotMotion{0, spot};
    entity->rejectedBody = 0;
}

bool IsReady(const ActorSyncEntry* sync)
{
    return sync && sync->status == 1;
}

// How many of the others in its list are ready.
int32_t CountReady(const ActorSyncEntry* sync)
{
    if (!sync)
        return 0;
    const auto ready = [](const WorldLink* link) { return reinterpret_cast<const ActorSyncEntry*>(link)->status == 1; };
    int32_t count = IsReady(sync) ? 1 : 0;
    for (const WorldLink* link = sync->link.prev; link && link->prev; link = link->prev)
        count += ready(link);
    for (const WorldLink* link = sync->link.next; link; link = link->next)
        count += ready(link);
    return count - 1;
}
} // namespace

// 0x82496A30. Starts talking to the others at the meeting, facing the middle of them.
static void entityStrategyTownsfolk_StartTalking(TownsfolkStrategy* self, Entity* entity)
{
    TownsfolkSpot* const spot = self->spot;
    spot->talker = entity;
    const Vec4 point = SpotPoint(spot);
    WorldMessageTownsfolkStartTalking message{};
    WorldMessage_Init(&message, kMsgTownsfolkStartTalking);
    message.spot = spot;
    message.talker = entity;
    World_SendMessageInRadius(entity->world, SpotSize(spot), &message, &point, kEntityGridType);
    if (message.listenerCount > 0)
        self->spotPlace = AddScaled(Vec4{}, message.listenerPositionSum, 1.0f / static_cast<float>(message.listenerCount));
    else if (spot->kind <= 4)
        self->spotPlace = spot->position;
    actorStrategy_SetState(self, kActorStrategyTalking);
}

// 0x82496B78. Listens to who talks, turning to the middle of the meeting first with turn set.
static void entityStrategyTownsfolk_ListenTo(TownsfolkStrategy* self, Entity* entity, const Entity* talker,
                                                    int32_t turn)
{
    constexpr float kRadiansToDegrees = 57.295776f;
    self->spotPlace = talker->position;
    actorStrategy_SetState(self, kActorStrategyListen);
    if (!turn)
        return;
    float yaw = 0.0f;
    float angles[3];
    Vector3_ToYaw(&yaw, Sub(self->spot->center, entity->position));
    Entity_GetWorldAngles(entity, angles);
    ActorGoal* const goal = actorMind_AppendGoal(entity->mind, kActorGoalStepInDirection);
    ActorGoal_Param<float>(goal, 0x18) = (yaw - angles[1]) * kRadiansToDegrees;
    ActorGoal_Param<float>(goal, 0x20) = self->listenTurnTime;
    ActorGoal_Param<int32_t>(goal, 0x2C) = 1;
    ActorGoal_Param<int32_t>(goal, 0x28) = 1;
    ActorGoal_Param<float>(goal, 0x24) = 0.4f;
}

// 0x82496C40. Stops talking: a random one of the others that are ready goes on, or the meeting is over.
static void entityStrategyTownsfolk_StopTalking(TownsfolkStrategy* self, Entity* entity)
{
    TownsfolkSpot* const spot = self->spot;
    spot->talker = nullptr;
    WorldMessageTownsfolkStopTalking message{};
    WorldMessage_Init(&message, kMsgTownsfolkStopTalking);
    message.spot = spot;
    message.talker = entity;
    const Vec4 point = SpotPoint(spot);
    const int32_t others = CountReady(entity->syncEntry);
    if (actor_state::Random() <= self->meetingEndChance || others <= 0)
    {
        message.nextTalkerIndex = kNoOne;
        if (spot->kind < 5)
            spot->center = point;
    }
    else
    {
        message.nextTalkerIndex = static_cast<int32_t>(actor_state::Random() * static_cast<float>(others));
    }
    World_SendMessageInRadius(entity->world, SpotSize(spot), &message, &point, kEntityGridType);
}

// 0x82495B80. Walks to spots of kind 0; now and then finds something to do on the way.
static void entityStrategyTownsfolk_UpdateExplore(TownsfolkStrategy* self, Entity* entity, ActorMind* mind,
                                               const ActorBody* body)
{
    constexpr float kArrivedSq = 25.0f;
    if (!HasAgent(entity))
        return;
    bool arrived = false;
    if (!HasGoals(mind))
    {
        const bool remember = self->previousStrategy != kActorStrategyApproach && mind->lastGoalResult != kActorGoalFailed;
        entityStrategyTownsfolk_LeaveSpot(self, self->spot, entity, remember);
        if (self->idlesAtSpot)
        {
            self->idlesAtSpot = 0;
            actorStrategy_SetState(self, kActorStrategyIdle);
            return;
        }
        arrived = true;
    }
    CountDown(&self->thinkDelay, entity->frameTime);
    if (self->thinkDelay == 0.0f)
    {
        self->thinkDelay = self->thinkInterval;
        if (actor_state::Random() <= self->changeChance)
        {
            int32_t found = 0;
            if (actor_state::Random() > self->talkChance)
            {
                found = entityStrategyTownsfolk_ChooseSpot(self, entity, 1, 1);
            }
            else
            {
                WorldMessageTownsfolkTalkCandidate message{};
                WorldMessage_Init(&message, kMsgTownsfolkTalkCandidate);
                message.position = entity->position;
                message.nearestDistanceSq = self->talkRange * self->talkRange;
                message.asker = entity;
                World_SendMessageInRadius(entity->world, self->talkRange, &message, &entity->position, kEntityGridType);
                if (message.nearest)
                    found = entityStrategyTownsfolk_MeetHalfWay(self, entity, message.nearest);
            }
            if (found)
            {
                self->idlesAtSpot = 0;
                self->changeChance = self->startChangeChance;
                Navigation* const navigation = entity->navigation;
                if (navigation->holder)
                {
                    Navigation_CancelQueries(navigation);
                    if (navigation->holder->walk->path)
                        NavigationHolder_DestroyPath(navigation->holder);
                }
                navigation->releasesWhenFree = 0;
                actorStrategy_SetState(self, kActorStrategyApproach);
                return;
            }
        }
        self->changeChance += self->changeChanceStep;
    }
    if (!arrived)
    {
        if (self->idlesAtSpot || !Flag(body, kActorBodyFlagIsWalking))
            return;
        const Vec4 way = Sub(entity->position, entity_mind::Destination(mind));
        if (way.x * way.x + way.z * way.z > kArrivedSq)
            return;
        entityStrategyTownsfolk_LeaveSpot(self, self->spot, entity, 1);
    }
    self->idlesAtSpot = actor_state::Random() <= self->idleChance;
    if (!entityStrategyTownsfolk_ChooseSpot(self, entity, 0, 0))
    {
        const LevelElementFillerRegionEntry* const region = self->region;
        const bool outside =
            region && !LevelElementFillerRegionEntry_ContainsPoint(
                          region, Vec4{region->roamMargin, region->roamMargin, region->roamMargin, region->roamMargin}, entity->position);
        actorStrategy_SetState(self, outside ? kActorStrategyReturnToSetupPosition : kActorStrategyFar);
        return;
    }
    SetDestination(mind, self->spotPlace);
    if (!Flag(body, kActorBodyFlagIsWalking) && !Flag(body, kActorBodyFlagIsStanding))
    {
        constexpr size_t kNameSize = 0x40;
        ActorGoal* const wait = actorMind_AppendGoal(mind, kActorGoalWaitForFlag);
        String_CopyTruncated(&ActorGoal_Param<char>(wait, 0x18), kNameSize,
                             kActorBodyFlagNameTable[kActorBodyFlagIsStanding - 1]);
        ActorGoal_Param<int32_t>(wait, 0x58) = 1;
    }
    for (WorldLink* link = mind->goals.next; link; link = link->next)
    {
        auto* const goal = reinterpret_cast<ActorGoal*>(link);
        if (goal->type == kActorGoalWalkToDestination)
        {
            actorMind_RemoveGoal(mind, goal);
            break;
        }
    }
    ActorGoal* const walk = actorMind_AppendGoal(mind, kActorGoalWalkToDestination);
    ActorGoal_Param<float>(walk, 0x18) = self->stopDistance;
    ActorGoal_Param<float>(walk, 0x1C) = self->slowDistance;
    ActorGoal_Param<float>(walk, 0x20) = 1.0f;
    ActorGoal_Param<float>(walk, 0x24) = self->idlesAtSpot ? 3.0f : 0.0f;
    ActorGoal_Param<int32_t>(walk, 0x30) = 1;
    ActorGoal_Param<float>(walk, 0x38) = 2.0f;
    ActorGoal_Param<float>(walk, 0x3C) = 1.0f;
    ActorGoal_Param<float>(walk, 0x40) = 5.0f;
    ActorGoal_Param<float>(walk, 0x44) = 2.5f;
    ActorGoal_Param<float>(walk, 0x48) = 5.0f;
    ActorGoal_Param<float>(walk, 0x54) = 0.2f;
    ActorGoal_Param<float>(walk, 0x58) = 0.2f;
    ActorGoal_Param<float>(walk, 0x5C) = 0.3f;
}

// 0x82494B70
static void entityStrategyTownsfolk_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(TownsfolkStrategy);
    sizes->paramsSize = sizeof(TownsfolkParams);
}

// 0x82494B88
static int32_t entityStrategyTownsfolk_Init(Object* object, const ObjCreateParams* params)
{
    constexpr uint32_t kGridTypeNPC = 0x20;
    TownsfolkStrategy* const self = Self(object);
    const auto* const own = static_cast<const TownsfolkParams*>(params);
    self->spotSearchRadius = own->spotSearchRadius;
    self->firstKindSearchRadius = own->firstKindSearchRadius;
    self->spotSearchHeight = own->spotSearchHeight;
    self->spotSearchForward = own->spotSearchForward;
    self->minSpotWeight = own->minSpotWeight;
    self->goesToFullSpots = own->goesToFullSpots;
    self->stopDistance = own->stopDistance;
    self->slowDistance = own->slowDistance;
    self->idleChance = own->idleChance;
    self->idlesAtSpot = 0;
    self->thinkInterval = 1.0f / own->thinksPerSecond;
    self->thinkDelay = self->thinkInterval;
    self->startChangeChance = own->startChangeChance;
    self->changeChance = own->startChangeChance;
    self->changeChanceStep = own->changeChanceStep;
    self->talkChance = own->talkChance;
    self->talkRange = own->talkRange;
    self->meetingCapacity = own->meetingCapacity;
    self->attractRange = own->attractRange;
    self->attractedChance = own->attractedChance;
    self->meetingEndChance = own->meetingEndChance;
    self->meetingWaitTime = own->meetingWaitTime;
    self->meetingDelay = own->meetingWaitTime;
    self->maxListenDelay = own->maxListenDelay;
    self->listenTurnTime = own->listenTurnTime;
    self->meetingDistance = own->meetingDistance;
    self->meetingRadius = own->meetingRadius;
    std::copy(std::begin(own->dialogs), std::end(own->dialogs), self->dialogs);
    self->dialogId = kNoDialog;
    self->regionKind = kNoDialogs;
    self->entity->gridEntry.typeBits |= kGridTypeNPC;
    return 1;
}

// 0x82494CB0
static void entityStrategyTownsfolk_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                          GameWorld* world)
{
    constexpr int32_t kDialogOver = -3;
    // What it does once it's at a spot, by the spot's kind.
    constexpr int32_t kSpotStates[] = {kActorStrategyExplore, kActorStrategyNear, kActorStrategySit,
                                       kActorStrategyObserve, kActorStrategyEat}; // 0x82102140
    TownsfolkStrategy* const self = Self(object);
    banjoactorStrategy_Step(object, mind, body, entity, world);
    const bool stays = self->currentStrategy == kActorStrategyKnockedDown || self->currentStrategy == kActorStrategySit ||
                       (self->currentStrategy == kActorStrategyEvadeVehicle && HasGoals(Mind(self)));
    if (!stays && self->threateningVehicle)
    {
        entityStrategyTownsfolk_LeaveSpot(self, self->spot, entity, 0);
        entity->targetVehicle = self->threateningVehicle;
        actorStrategy_SetState(self, kActorStrategyEvadeVehicle);
    }
    // The meeting is over once it's alone there.
    const auto leaveIfAlone = [&] {
        if (static_cast<int32_t>(self->spot->occupantCount) <= 1)
            Explore(self);
    };
    switch (self->currentStrategy)
    {
    case kActorStrategyApproach:
        if (HasGoals(mind))
            break;
        if (self->spot && self->isAtSpot && self->spot->kind < std::size(kSpotStates))
            actorStrategy_SetState(self, kSpotStates[self->spot->kind]);
        else
            Explore(self);
        break;
    case kActorStrategyEat:
    case kActorStrategyIdle:
    case kActorStrategyInteractive:
    case kActorStrategyObserve:
    case kActorStrategySit:
    case kActorStrategyWait:
        if (!HasGoals(mind))
            Explore(self);
        break;
    case kActorStrategyEvadeVehicle:
        if (!self->threateningVehicle)
            Explore(self);
        break;
    case kActorStrategyExplore:
        entityStrategyTownsfolk_UpdateExplore(self, entity, mind, body);
        break;
    case kActorStrategyFar:
        CountDown(&self->thinkDelay, entity->frameTime);
        if (HasGoals(mind))
            break;
        self->recentSpots[self->nextRecentSpot] = nullptr;
        if (++self->nextRecentSpot >= kTownsfolkRecent)
            self->nextRecentSpot = 0;
        Explore(self);
        break;
    case kActorStrategyKnockedDown:
        if (!HasGoals(mind) && Flag(body, kActorBodyFlagIsStanding) && !banjoactorStrategy_QueueHitDialog(self))
            Explore(self);
        break;
    case kActorStrategyListen:
        if (CountDown(&self->meetingDelay, entity->frameTime))
        {
            SetDestination(mind, self->spotPlace);
            PlayAction(mind, "listen");
        }
        if (self->meetingDelay > 0.0f)
            break;
        if (HasGoals(mind))
        {
            leaveIfAlone();
        }
        else if (const Entity* const talker = self->spot->talker)
        {
            self->spotPlace = talker->position;
            actorStrategy_SetState(self, kActorStrategyListen);
        }
        else
        {
            Explore(self);
        }
        break;
    case kActorStrategyNear:
        if (CountDown(&self->meetingDelay, entity->frameTime))
        {
            self->meetingDelay = self->meetingWaitTime;
            Explore(self);
        }
        else if (!HasGoals(mind))
        {
            if (const Entity* const talker = self->spot->talker)
                entityStrategyTownsfolk_ListenTo(self, entity, talker, 1);
            else
                entityStrategyTownsfolk_StartTalking(self, entity);
        }
        break;
    case kActorStrategyReturnToSetupPosition:
        if (HasGoals(mind))
            break;
        ForgetSpots(self);
        Explore(self);
        break;
    case kActorStrategyTalking:
        if (HasGoals(mind))
            leaveIfAlone();
        else
            entityStrategyTownsfolk_StopTalking(self, entity);
        break;
    default:
        break;
    }
    if (self->dialogId != kNoDialog)
    {
        const Dialog* const dialog = Dialog_FindById(world->level->dialogQueue, self->dialogId);
        if (!dialog || dialog->lineIndex == kDialogOver)
        {
            actor_state::ClearFlag(body, kActorBodyFlagIsInDialog);
            self->dialogId = kNoDialog;
        }
    }
    self->threateningVehicle = nullptr;
}

// 0x82511058. Takes the first region that holds the point, give or take 5 in height.
static int32_t entityStrategyTownsfolk_TakeRegionAtPoint(void* entry, void* context)
{
    const auto* const region = static_cast<const LevelElementFillerRegionEntry*>(static_cast<const ObjectGridEntry*>(entry)->owner);
    auto* const search = static_cast<SpotRegionSearch*>(context);
    if (!LevelElementFillerRegionEntry_ContainsPoint(region, Vec4{0.0f, 5.0f, 0.0f, 0.0f}, search->point))
        return 1;
    search->region = region;
    return 0;
}

// 0x82495980. Goes to the meeting the message is about when asked to, or by chance.
static void entityStrategyTownsfolk_AnswerAttract(TownsfolkStrategy* self, Entity* entity,
                                                         const WorldMessageTownsfolkAttract* message)
{
    if (self->spot == message->spot)
        return;
    if (entity != message->partner && (IsBusy(self) || actor_state::Random() > self->attractedChance))
        return;
    if (entityStrategyTownsfolk_SwitchToSpot(self, entity, message->spot))
        actorStrategy_SetState(self, kActorStrategyApproach);
}

// 0x82495A88. Its entity has left the world: ends all it does at its spot, and its dialog.
static void entityStrategyTownsfolk_OnRemovedFromWorld(TownsfolkStrategy* self, Entity* entity,
                                                                  const void* message)
{
    const auto* const removed = static_cast<const WorldMessageAvatarInserted*>(message); // the same shape
    if (reinterpret_cast<const Entity*>(removed->object) != entity)
        return;
    if (self->currentStrategy == kActorStrategyTalking && self->spot && self->spot->talker == entity)
        entityStrategyTownsfolk_StopTalking(self, entity);
    ReleaseSpotPart(self->spot, entity);
    entityStrategyTownsfolk_LeaveSpot(self, self->spot, entity, 0);
    RingQueueHolder* const dialogs = removed->world->level->dialogQueue;
    if (RingQueue_Count(dialogs) && self->dialogId != kNoDialog)
        Dialog_StopCurrent(dialogs, self->dialogId);
}

// 0x82497040. Queues its dialog for the region it was put in.
static void entityStrategyTownsfolk_QueueRegionDialog(TownsfolkStrategy* self, Entity* entity)
{
    const AssetId* const dialog = &self->dialogs[self->regionKind];
    DialogManager* const dialogs = entity->world->level->dialogQueue;
    if (!*dialog || RingQueue_Count(dialogs))
        return;
    self->dialogId = Dialog_QueueAsset(dialogs, dialog, reinterpret_cast<SceneListObject*>(entity),
                                        g_session.players[0], "", 1, nullptr, 0, nullptr, 1, 0, 0, 0);
}

// 0x824950F0
static void entityStrategyTownsfolk_HandleMessage(Object* object, void* message)
{
    constexpr int32_t kGoalFlagArrived = 4;
    constexpr int32_t kRegionGridType = 10;
    constexpr float kRegionReach = 0.01f;
    constexpr float kFacingAny = -1.0f;
    constexpr int32_t kCanNotTalkFlags[] = {kActorBodyFlagIsBeingHit, kActorBodyFlagIsGettingUp,
                                            kActorBodyFlagIsInKnockDown, kActorBodyFlagIsSitting}; // 0x82124BD4
    TownsfolkStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    banjoactorStrategy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgAvatarHitByActor:
        Entity_WasHitByPlayerInShowdownTown(entity, static_cast<const WorldMessageHitByActor*>(message)->attacker, nullptr);
        break;
    case kObjMsgAvatarSceneInsert:
    {
        ObjectGrid* const grid = &static_cast<const WorldMessageWorld*>(message)->world->objectGrid;
        SpotRegionSearch search{nullptr, entity->position};
        const int32_t slot = ObjectGrid_ClaimQuerySlot(grid);
        ObjectGrid_QueryCube(grid, &entity->position, kRegionReach, kRegionGridType,
                             entityStrategyTownsfolk_TakeRegionAtPoint, slot, &search);
        grid->slotsInUse[slot] = 0;
        self->region = search.region;
        if (search.region)
            self->regionKind = search.region->dialogIndex;
        break;
    }
    case kObjMsgActorGoalFlagSet:
        if (static_cast<const WorldMessageGoalFlagSet*>(message)->goalFlag == kGoalFlagArrived)
            self->isAtSpot = 1;
        break;
    case kMsgActorNPCAccept:
        static_cast<WorldMessageNPCAccept*>(message)->acceptedBy = entity;
        break;
    case kMsgActorNPCPreTalkTo:
        self->spotPlace = static_cast<const WorldMessageNPCPreTalkTo*>(message)->facePoint;
        actor_state::SetFlag(entity->body, kActorBodyFlagIsInDialog);
        actorStrategy_SetState(self, kActorStrategyInteractive);
        break;
    case kMsgActorNPCTalkTo:
        entityStrategyTownsfolk_QueueRegionDialog(self, entity);
        break;
    case kMsgActorPlayerTalkToQuery:
        if (self->dialogs[self->regionKind] &&
            !actorBody_HasAnyFlag(entity->body, kCanNotTalkFlags, static_cast<int32_t>(std::size(kCanNotTalkFlags))) &&
            entity->isOnNavigation)
        {
            Entity_AnswerTalkQuery(entity, static_cast<WorldMessagePlayerTalkToQuery*>(message), 0, 0, kFacingAny);
        }
        break;
    case kObjMsgSceneActorHit:
    {
        const auto* const hit = static_cast<const WorldMessageActorHit*>(message);
        if (hit->actor != entity)
            break;
        if (self->currentStrategy == kActorStrategyTalking && self->spot && self->spot->talker == entity)
            entityStrategyTownsfolk_StopTalking(self, entity);
        ForgetSpots(self);
        actorStrategy_SetState(self, kActorStrategyKnockedDown);
        Entity_WasHitByPlayerInShowdownTown(entity, hit->attacker, entity->body->attacker);
        break;
    }
    case kObjMsgSceneAvatarRemoved:
        entityStrategyTownsfolk_OnRemovedFromWorld(self, entity, message);
        break;
    case kObjMsgSceneBegin:
        Entity_EnsureHiddenTargetBox(entity);
        break;
    case kMsgTownsfolkAttract:
        entityStrategyTownsfolk_AnswerAttract(self, entity,
                                                     static_cast<const WorldMessageTownsfolkAttract*>(message));
        break;
    case kMsgTownsfolkStartTalking:
    {
        auto* const start = static_cast<WorldMessageTownsfolkStartTalking*>(message);
        if (start->talker == entity || self->spot != start->spot || !IsReady(entity->syncEntry))
            break;
        entityStrategyTownsfolk_ListenTo(self, entity, start->talker, self->currentStrategy == kActorStrategyApproach);
        start->listenerPositionSum = AddScaled(start->listenerPositionSum, entity->position, 1.0f);
        ++start->listenerCount;
        break;
    }
    case kMsgTownsfolkStopTalking:
    {
        auto* const stop = static_cast<WorldMessageTownsfolkStopTalking*>(message);
        if (self->spot != stop->spot || !IsReady(entity->syncEntry))
            break;
        if (stop->nextTalkerIndex == kNoOne)
        {
            Explore(self);
        }
        else if (stop->talker != entity)
        {
            if (stop->visitedCount == stop->nextTalkerIndex)
                entityStrategyTownsfolk_StartTalking(self, entity);
            ++stop->visitedCount;
        }
        break;
    }
    case kMsgTownsfolkTalkCandidate:
    {
        auto* const candidate = static_cast<WorldMessageTownsfolkTalkCandidate*>(message);
        if (candidate->asker == entity || IsBusy(self))
            break;
        const float distanceSq = DistanceSq(candidate->position, entity->position);
        if (distanceSq < candidate->nearestDistanceSq)
        {
            candidate->nearestDistanceSq = distanceSq;
            candidate->nearest = entity;
        }
        break;
    }
    default:
        break;
    }
}

// 0x82495550
static void entityStrategyTownsfolk_OnEnter(Object* object, int32_t state, int32_t old)
{
    TownsfolkStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    ActorMind* const mind = entity->mind;
    ActorBody* const body = entity->body;
    // Goes to the spot itself, for the kinds that have a place.
    const auto toSpot = [&] {
        if (self->spot->kind <= 4)
            self->spotPlace = self->spot->position;
        SetDestination(mind, self->spotPlace);
    };
    switch (state)
    {
    case kActorStrategyApproach:
        // Those going to the same spot wait for one another: its address is the key.
        entity->syncKey = static_cast<int32_t>(Caff_Address(self->spot));
        SetDestination(mind, self->spotPlace);
        self->isAtSpot = 0;
        PlayAction(mind, "approach");
        break;
    case kActorStrategyEat:
        toSpot();
        PlayAction(mind, "eat");
        break;
    case kActorStrategyEvadeVehicle:
        PlayAction(mind, "evadevehicle");
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    case kActorStrategyExplore:
        break;
    case kActorStrategyFar:
        PlayAction(mind, "far");
        break;
    case kActorStrategyIdle:
        PlayAction(mind, "idle");
        break;
    case kActorStrategyInteractive:
        SetDestination(mind, self->spotPlace);
        PlayAction(mind, "talktoplayer");
        break;
    case kActorStrategyKnockedDown:
        PlayAction(mind, "knockeddown");
        break;
    case kActorStrategyListen:
        self->meetingDelay = actor_state::Random() * self->maxListenDelay;
        break;
    case kActorStrategyNear:
        self->meetingDelay = self->meetingWaitTime;
        PlayAction(mind, "startconversation");
        break;
    case kActorStrategyObserve:
        toSpot();
        PlayAction(mind, "shop");
        break;
    case kActorStrategyReturnToSetupPosition:
        PlayAction(mind, "returntonearspawn");
        break;
    case kActorStrategySit:
        if (self->spot->isMade)
        {
            if (!TownsfolkSpot_IsUprightAndStill(entity->world, self->spot))
            {
                Explore(self);
                return;
            }
            TownsfolkSpots_HoldSpotStill(&entity->world->level->townsfolkSpots, self->spot, entity);
        }
        toSpot();
        body->jumpGoal[0] = self->spotPlace.x;
        body->jumpGoal[1] = self->spotPlace.y;
        body->jumpGoal[2] = self->spotPlace.z;
        body->hasJumpGoal = 1;
        PlayAction(mind, "sit");
        break;
    case kActorStrategyTalking:
        SetDestination(mind, self->spotPlace);
        PlayAction(mind, "talk");
        break;
    case kActorStrategyWait:
        PlayAction(mind, "wait");
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x824958E0
static void entityStrategyTownsfolk_OnLeave(Object* object, int32_t old, int32_t)
{
    TownsfolkStrategy* const self = Self(object);
    if (old == kActorStrategySit)
        ReleaseSpotPart(self->spot, self->entity);
    else if (old == kActorStrategyDying || old == kActorStrategyExitExclusionRegion || old == kActorStrategyStall)
        --self->busyCount;
}

// 0x822317C0
const ObjectClass* EntityStrategyTownsfolk_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyTownsfolk_GetSize, entityStrategyTownsfolk_Init, ObjectClass_DoNothing,
         entityStrategyTownsfolk_HandleMessage, nullptr},
        entityStrategyTownsfolk_Step,
        ObjectClass_DoNothing,
        entityStrategyTownsfolk_OnEnter,
        entityStrategyTownsfolk_OnLeave,
    };
    return &objectClass;
}
