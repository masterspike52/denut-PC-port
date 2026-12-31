#include "core/block_pool.h"
#include "game/actor_drone.h"
#include "game/entity_math.h"
#include "game/entity_strategy_vehicle.h"
#include "game/ingame_view.h"
#include "game/input.h"
#include "game/level_shapes.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/ui.h"

using namespace actor_state;
using namespace entity_strategy;

namespace
{
constexpr float kRadiansPerDegree = 0.017453292f;
constexpr float kMetresPerMile = 0.4470278f; // miles per hour as metres per second
constexpr float kListTime = 3.0f;            // how often they list their targets again
constexpr int32_t kCommonShopScene = 75;          // the common shop's, for IngameView_FindFullViewportScene
constexpr uint32_t kShapeWait = 0x20;
constexpr uint32_t kButtonA = 0x1000;
constexpr uint32_t kGridTypeAsks = 0x20; // of an entity a player may talk to
constexpr float kSumoFacing = 0.13089969f;   // flt_82DA32C4

struct JoggerStrategy : BanjoActorStrategy // 284 bytes on the Xbox
{
    int32_t isTarget;                // 0xA0, set, it's a target itself
    AssetId shapeGoals;              // 0xA4, the goals of a shape it comes into, or 0
    AssetId targetGoals;             // 0xA8, those of a target its buggy finds, or 0
    int32_t chasesFacedTarget;       // 0xAC, set, its buggy goes for the target it faces
    float chaseAngle;                // 0xB0, how closely; an angle in radians, compared with a cosine
    float unkB4;                     // 0xB4
    StrategyWeapon weapon;           // 0xB8
    float courseSpeed;               // 0xDC, its NavigateCourse goal's 0x1C
    float offPathLimit;              // 0xE0, and 0x20
    int32_t isMovedAlongPath;        // 0xE4, and 0x18; set, its vehicle's noSplitCount goes up too
    int32_t setsUpVehicle;           // 0xE8, what Vehicle_SetUpForStrategy gets
    int32_t showsIndicator;          // 0xEC, set, the local players get its indicator
    int32_t avoidsVehicles;          // 0xF0, set, it gets out of a vehicle's way
    const LevelShape* currentShape;  // 0xF4, the shape it's in
    const LevelShape* previousShape; // 0xF8, the last it left
    int32_t answersTalk;             // 0xFC, set, it answers talk queries
    uint8_t unk100[4];
    float waitTimeLeft;    // 0x104, how long it still waits
    float defaultWaitTime; // 0x108, how long it does in a shape that gives no time
    AssetId talkDialog;    // 0x10C, the dialog of its talk, or 0
    AssetId talkScript;    // 0x110, its script, or 0
    Array* targets;        // 0x114, its targets, or null
    float listDelay;       // 0x118, the time until it lists them again
};

struct JoggerParams : BanjoActorStrategyParams
{
    int32_t isTarget;          // 0x278
    int32_t joggerHealth;      // 0x27C, above 0, startHealth
    AssetId shapeGoals;        // 0x280
    AssetId targetGoals;       // 0x284
    int32_t chasesFacedTarget; // 0x288
    float chaseAngle;          // 0x28C, in degrees
    float unk290;              // 0x290
    float weaponTimes[6]; // 0x294, weapon's
    float courseSpeed;        // 0x2AC
    float offPathLimit;       // 0x2B0
    int32_t isMovedAlongPath; // 0x2B4
    int32_t setsUpVehicle;    // 0x2B8
    int32_t showsIndicator;   // 0x2BC
    int32_t avoidsVehicles;   // 0x2C0
    int32_t answersTalk;      // 0x2C4
    AssetId talkDialog;       // 0x2C8
    AssetId talkScript;       // 0x2CC
    int32_t defaultWaitTime;  // 0x2D0
    uint8_t unk2D4[4];
};
static_assert(sizeof(JoggerParams) == 0x2D8);

struct RacerStrategy : BanjoActorStrategy // 248 bytes on the Xbox
{
    float raceSpeed;          // 0xA0, how fast it goes in miles an hour, 0 to leave its body's
    float offPathLimit;       // 0xA4, its goals' speed
    int32_t isMovedAlongPath; // 0xA8, its NavigateCourse goal's 0x18; set, its vehicle's noSplitCount goes up too
    int32_t setsUpVehicle;    // 0xAC, what Vehicle_SetUpForStrategy gets
    uint8_t unkB0[4];
    int32_t keepsLevelWithPlayers; // 0xB4, set, the next four go to its block on its path
    float levelBlend;              // 0xB8
    float behindRange;             // 0xBC
    float aheadRange;              // 0xC0
    float levelRange;              // 0xC4
    uint8_t unkC8[4];
    Array* targets;        // 0xCC, its targets, or null
    float listDelay;       // 0xD0, the time until it lists them again
    StrategyWeapon weapon; // 0xD4
};

struct RacerParams : BanjoActorStrategyParams
{
    float raceSpeed;          // 0x278
    float offPathLimit;       // 0x27C
    int32_t isMovedAlongPath; // 0x280
    int32_t setsUpVehicle;    // 0x284
    uint8_t unk288[4];
    int32_t keepsLevelWithPlayers; // 0x28C
    float levelBlend;              // 0x290
    float behindRange;             // 0x294
    float aheadRange;              // 0x298
    float levelRange;              // 0x29C
    float weaponTimes[6]; // 0x2A0, weapon's
};
static_assert(sizeof(RacerParams) == 0x2B8);

struct SumoStrategy : BanjoActorStrategy // 208 bytes on the Xbox
{
    alignas(16) Vec4 ringCentre; // 0xA0, the middle of the ring
    float ringRadius;            // 0xB0, its radius
    float edgeDistance;          // 0xB4, how far it is from the edge
    uint8_t unkB8[0x18];
};

// Turns to get out of the way of the vehicle about to run into it.
void Evade(JoggerStrategy* self, ActorMind* mind, Entity* entity)
{
    entity->targetVehicle = self->threateningVehicle;
    actorMind_ClearGoals(mind, nullptr);
    actorStrategy_SetState(self, kActorStrategyEvadeVehicle);
}
} // namespace

// 0x82488CD0
static void entityStrategyJogger_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(JoggerStrategy);
    sizes->paramsSize = sizeof(JoggerParams);
}

// 0x82488CE8
static int32_t entityStrategyJogger_Init(Object* object, const ObjCreateParams* objParams)
{
    auto* const self = static_cast<JoggerStrategy*>(object);
    const auto* const params = static_cast<const JoggerParams*>(objParams);
    self->isTarget = params->isTarget;
    if (params->joggerHealth > 0)
        self->startHealth = static_cast<float>(params->joggerHealth);
    self->shapeGoals = params->shapeGoals;
    self->targetGoals = params->targetGoals;
    self->chasesFacedTarget = params->chasesFacedTarget;
    self->chaseAngle = params->chaseAngle * kRadiansPerDegree;
    self->unkB4 = params->unk290;
    self->listDelay = kListTime;
    StrategyWeapon_Init(&self->weapon, params->weaponTimes);
    self->courseSpeed = params->courseSpeed;
    self->isMovedAlongPath = params->isMovedAlongPath;
    self->setsUpVehicle = params->setsUpVehicle;
    self->offPathLimit = params->offPathLimit;
    self->showsIndicator = params->showsIndicator;
    self->avoidsVehicles = params->avoidsVehicles;
    self->answersTalk = params->answersTalk;
    self->defaultWaitTime = static_cast<float>(params->defaultWaitTime);
    self->talkDialog = params->talkDialog;
    self->talkScript = params->talkScript;
    if (self->answersTalk)
        self->entity->gridEntry.typeBits |= kGridTypeAsks;
    return 1;
}

// 0x82488E10
static void entityStrategyJogger_Destroy(Object* object)
{
    auto* const self = static_cast<JoggerStrategy*>(object);
    actorMind_SetPath(Mind(self), nullptr);
    if (self->targets)
        Mem_Free(self->targets);
}

// 0x82489630. Whether it has just come into a shape it wasn't in last; the shape or its params say how long it waits.
static bool entityStrategyJogger_HasEnteredWaitShape(JoggerStrategy* self, const Entity* entity)
{
    if (self->currentShape)
    {
        if (!LevelShape_ContainsPoint(&entity->position, self->currentShape))
        {
            self->previousShape = self->currentShape;
            self->currentShape = nullptr;
        }
        return false;
    }
    const LevelShape* const shape = LevelShapes_FindByFlagsContainingPoint(&entity->world->levelShapes, &entity->position, kShapeWait, 0);
    if (!shape || shape == self->previousShape)
        return false;
    self->currentShape = shape;
    self->waitTimeLeft = shape->amount ? static_cast<float>(shape->amount) : self->defaultWaitTime;
    return true;
}

// 0x82489700. Presses A while it faces its target.
static void entityStrategyJogger_ChaseFacedTarget(const JoggerStrategy* self, Entity* entity)
{
    const TargetBox* const target = entity->mind->target;
    if (!target)
        return;
    const Vec4 direction = Vec3_Normalize(Sub(BoxMiddle(target), entity->position));
    const float scale = 1.0f / (entity->modelScale * entity->scaleZ);
    if (Dot3(entity->transform.r[2], direction) * scale > self->chaseAngle && entity->pad)
        PadState_OrButtons(entity->pad, kButtonA);
}

// 0x82488E58
static void entityStrategyJogger_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                       GameWorld* world)
{
    auto* const self = static_cast<JoggerStrategy*>(object);
    banjoactorStrategy_Step(object, mind, body, entity, world);
    switch (self->currentStrategy)
    {
    case kActorStrategyDriveBuggyRoundCourse:
        if (self->targetGoals && !mind->target)
        {
            if (TargetBox* const found = actorStrategy_FindTarget(self))
            {
                actorMind_SetTarget(mind, found, 0);
                actorMind_PrependGoalsFromAsset(mind, &self->targetGoals);
            }
        }
        if (self->chasesFacedTarget)
            entityStrategyJogger_ChaseFacedTarget(self, entity);
        if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    case kActorStrategyEvadeVehicle:
        if (!self->threateningVehicle)
        {
            actorStrategy_SetState(self, kActorStrategyFar);
        }
        else if (!HasGoals(mind))
        {
            entity->targetVehicle = self->threateningVehicle;
            PlayAction(mind, "evadevehicle");
        }
        break;
    case kActorStrategyExploreDrive:
        if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyFar);
        FireAtTargets(self, &self->weapon, &self->targets, &self->listDelay, kListTime, entity->frameTime);
        break;
    case kActorStrategyFar:
        if (self->avoidsVehicles && self->threateningVehicle)
            Evade(self, mind, entity);
        else if (!mind->path)
            actorStrategy_SetState(self, kActorStrategyExploreDrive);
        else if (Flag(body, kActorBodyFlagIsInVehicle) && Flag(body, kActorBodyFlagIsDriver))
            actorStrategy_SetState(self, kActorStrategyNavigateCourse);
        else
            actorStrategy_SetState(self, Flag(body, kActorBodyFlagIsInBuggy) ? kActorStrategyDriveBuggyRoundCourse
                                                                             : kActorStrategyPatrol);
        break;
    case kActorStrategyIdle:
        if (HasGoals(mind))
            break;
        if (IngameView_FindFullViewportScene(kCommonShopScene))
            actorMind_AppendGoalsFromAsset(mind, &self->shapeGoals);
        else
            actorStrategy_SetState(self, kActorStrategyPatrol);
        break;
    case kActorStrategyNavigateCourse:
        FireAtTargets(self, &self->weapon, &self->targets, &self->listDelay, kListTime, entity->frameTime);
        break;
    case kActorStrategyPatrol:
        if (self->shapeGoals && entityStrategyJogger_HasEnteredWaitShape(self, entity))
        {
            if (self->waitTimeLeft > 0.0f)
            {
                actorStrategy_SetState(self, kActorStrategyPatrolWait);
                break;
            }
            actorMind_PrependGoalsFromAsset(mind, &self->shapeGoals);
        }
        if (self->avoidsVehicles && self->threateningVehicle)
            Evade(self, mind, entity);
        else if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    case kActorStrategyPatrolWait:
        if (entity_strategy::CountDown(&self->waitTimeLeft, entity->frameTime))
            actorStrategy_SetState(self, kActorStrategyPatrol);
        else if (!HasGoals(mind))
            actorMind_AppendGoalsFromAsset(mind, &self->shapeGoals);
        break;
    default:
        break;
    }
    self->threateningVehicle = nullptr;
}

// 0x82489518
static void entityStrategyJogger_JoinPath(JoggerStrategy* self)
{
    Entity* const entity = self->entity;
    ActorMind* const mind = entity->mind;
    if (mind->path)
        return;
    Entity* owner = entity;
    if (!entity->elementId)
    {
        owner = Entity_GetParent(entity);
        if (!owner && entity->body->physicsKind == 1)
            owner = entity->buggy;
    }
    if (owner)
        JoinElementPath(mind, owner);
}

// 0x82489860. Someone talks to it: while it waits its script begins, else its dialog.
static void entityStrategyJogger_StartTalk(JoggerStrategy* self)
{
    Entity* const entity = self->entity;
    GameWorld* const world = entity->world;
    if (self->currentStrategy == kActorStrategyPatrolWait && World_CanTakeScriptRequest(world))
    {
        if (!self->talkScript)
            return;
        void* const script = Asset_Get(&self->talkScript, 0);
        if (!script)
            return;
        World_PushScriptOnNewStack(world, script, 1);
        WorldScriptRequests_NoteStartedScript(&world->scriptRequests, script, &self->talkScript);
        actorMind_ClearGoals(entity->mind, nullptr);
        actorStrategy_SetState(self, kActorStrategyIdle);
        return;
    }
    if (!self->talkDialog || !World_CanTakeScriptRequest(world))
        return;
    RingQueueHolder* const queue = world->level->dialogQueue;
    if (!RingQueue_Count(queue))
        Dialog_QueueAsset(queue, &self->talkDialog, reinterpret_cast<SceneListObject*>(entity),
                             g_session.players[0], "", 1, nullptr, 0, nullptr, 0, 0, 0, 0);
}

// 0x82489230
static void entityStrategyJogger_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<JoggerStrategy*>(object);
    Entity* const vehicle = self->entity->ride;
    banjoactorStrategy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgActorNPCAccept:
        static_cast<StateEntityMessage*>(message)->entity = self->entity;
        break;
    case kMsgActorNPCTalkTo:
        entityStrategyJogger_StartTalk(self);
        break;
    case kMsgActorPlayerTalkToQuery:
        if (self->answersTalk)
            Entity_AnswerTalkQuery(self->entity, static_cast<WorldMessagePlayerTalkToQuery*>(message), 0, 1, -1.0f);
        break;
    case kObjMsgSceneBegin:
        entityStrategyJogger_JoinPath(self);
        if (self->isTarget)
            EnsureTargetBox(self->entity);
        if (vehicle)
        {
            Vehicle_SetUpForStrategy(vehicle, self->setsUpVehicle);
            if (self->isMovedAlongPath)
                ++vehicle->noSplitCount;
        }
        break;
    case kObjMsgSceneTargetRemoved:
        if (self->targets)
            RemoveTarget(self->targets, static_cast<const WorldMessageTargetRemoved*>(message)->target);
        break;
    case kMsgBanjoChallengeFullyInitialised:
        entityStrategyJogger_JoinPath(self);
        break;
    case kObjMsgBanjoSceneVehicleBreakUp:
        if (vehicle == static_cast<const WorldMessageObject*>(message)->object)
            Vehicle_SetUpForStrategy(vehicle, self->setsUpVehicle);
        break;
    default:
        break;
    }
}

// 0x824893B0
static void entityStrategyJogger_OnEnter(Object* object, int32_t state, int32_t old)
{
    auto* const self = static_cast<JoggerStrategy*>(object);
    const Entity* const entity = self->entity;
    ActorMind* const mind = entity->mind;
    switch (state)
    {
    case kActorStrategyDriveBuggyRoundCourse:
        PlayAction(mind, "buggyroundcourse");
        break;
    case kActorStrategyExploreDrive:
        PlayAction(mind, "randomdrive");
        break;
    case kActorStrategyFar:
        break;
    case kActorStrategyNavigateCourse:
    {
        ActorGoal* const goal = actorMind_AppendGoal(mind, kActorGoalNavigateCourse);
        ActorGoal_Param<int32_t>(goal, 0x18) = self->isMovedAlongPath;
        ActorGoal_Param<float>(goal, 0x1C) = self->courseSpeed;
        ActorGoal_Param<float>(goal, 0x20) = self->offPathLimit;
        if (self->showsIndicator)
            banjoactorStrategy_SetIndicator(self, entity->strategyIndicator);
        break;
    }
    case kActorStrategyPatrol:
        if (self->showsIndicator)
            banjoactorStrategy_SetIndicator(self, entity->strategyIndicator);
        PlayAction(mind, "jog");
        break;
    case kActorStrategyPatrolWait:
        if (self->showsIndicator)
            banjoactorStrategy_SetIndicator(self, entity->strategyIndicator);
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x824894B8
static void entityStrategyJogger_OnLeave(Object* object, int32_t old, int32_t)
{
    auto* const self = static_cast<JoggerStrategy*>(object);
    if (old == kActorStrategyNavigateCourse || old == kActorStrategyPatrol || old == kActorStrategyPatrolWait)
    {
        if (self->showsIndicator)
            banjoactorStrategy_RemoveIndicator(self);
    }
    else
    {
        LeaveState(self, old);
    }
}

// 0x82236978
const ObjectClass* EntityStrategyJogger_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyJogger_GetSize, entityStrategyJogger_Init, entityStrategyJogger_Destroy,
         entityStrategyJogger_HandleMessage, nullptr},
        entityStrategyJogger_Step,
        entityStrategyFatOaf_LateStep,
        entityStrategyJogger_OnEnter,
        entityStrategyJogger_OnLeave};
    return &objectClass;
}

// 0x82490388
static void entityStrategyRacer_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(RacerStrategy);
    sizes->paramsSize = sizeof(RacerParams);
}

// 0x824903A0
static int32_t entityStrategyRacer_Init(Object* object, const ObjCreateParams* objParams)
{
    auto* const self = static_cast<RacerStrategy*>(object);
    const auto* const params = static_cast<const RacerParams*>(objParams);
    self->raceSpeed = params->raceSpeed;
    self->isMovedAlongPath = params->isMovedAlongPath;
    self->setsUpVehicle = params->setsUpVehicle;
    self->offPathLimit = params->offPathLimit;
    self->listDelay = kListTime;
    self->keepsLevelWithPlayers = params->keepsLevelWithPlayers;
    self->levelBlend = params->levelBlend;
    self->behindRange = params->behindRange;
    self->aheadRange = params->aheadRange;
    self->levelRange = params->levelRange;
    StrategyWeapon_Init(&self->weapon, params->weaponTimes);
    ++self->entity->noCarryCount;
    return 1;
}

// 0x82490430
static void entityStrategyRacer_Destroy(Object* object)
{
    auto* const self = static_cast<RacerStrategy*>(object);
    --self->entity->noCarryCount;
    if (self->targets)
        Mem_Free(self->targets);
}

// 0x82490458
static void entityStrategyRacer_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                      GameWorld* world)
{
    auto* const self = static_cast<RacerStrategy*>(object);
    banjoactorStrategy_Step(object, mind, body, entity, world);
    switch (self->currentStrategy)
    {
    case kActorStrategyFar:
        if (mind->path && !mind->pathFollower->hasFinished)
            actorStrategy_SetState(self, Flag(body, kActorBodyFlagIsDriver) ? kActorStrategyNavigateCourse
                                                                            : kActorStrategyPatrol);
        break;
    case kActorStrategyNavigateCourse:
        if (!HasGoals(Mind(self)))
            actorStrategy_SetState(self, self->startStrategy);
        FireAtTargets(self, &self->weapon, &self->targets, &self->listDelay, kListTime, entity->frameTime);
        break;
    case kActorStrategyPatrol:
        if (!HasGoals(Mind(self)))
            actorStrategy_SetState(self, self->startStrategy);
        break;
    default:
        break;
    }
}

// 0x824905C0
static void entityStrategyRacer_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<RacerStrategy*>(object);
    Entity* const vehicle = Mind(self)->entity->ride;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneBegin:
        EnsureTargetBox(self->entity);
        if (vehicle)
        {
            Vehicle_SetUpForStrategy(vehicle, self->setsUpVehicle);
            if (self->isMovedAlongPath)
                ++vehicle->noSplitCount;
        }
        break;
    case kObjMsgSceneTargetRemoved:
        if (self->targets)
            RemoveTarget(self->targets, static_cast<const WorldMessageTargetRemoved*>(message)->target);
        break;
    case kObjMsgBanjoSceneVehicleBreakUp:
        if (vehicle == static_cast<const WorldMessageObject*>(message)->object)
            Vehicle_SetUpForStrategy(vehicle, self->setsUpVehicle);
        break;
    default:
        break;
    }
    banjoactorStrategy_HandleMessage(object, message);
}

// 0x824906C8
static void entityStrategyRacer_OnEnter(Object* object, int32_t state, int32_t old)
{
    auto* const self = static_cast<RacerStrategy*>(object);
    const Entity* const entity = self->entity;
    ActorMind* const mind = entity->mind;
    ActorBody* const body = entity->body;
    switch (state)
    {
    case kActorStrategyNavigateCourse:
    {
        WorldPathFollower* const block = mind->pathFollower;
        ActorGoal* const goal = actorMind_AppendGoal(mind, kActorGoalNavigateCourse);
        ActorGoal_Param<int32_t>(goal, 0x18) = self->isMovedAlongPath;
        ActorGoal_Param<float>(goal, 0x1C) = self->raceSpeed;
        ActorGoal_Param<float>(goal, 0x20) = self->offPathLimit;
        block->isRanked = 1;
        if (self->keepsLevelWithPlayers)
        {
            block->keepsLevelWithPlayers = 1;
            block->behindRange = self->behindRange;
            block->aheadRange = self->aheadRange;
            block->levelBlend = self->levelBlend;
            block->levelRange = self->levelRange;
        }
        banjoactorStrategy_SetIndicator(self, entity->strategyIndicator);
        break;
    }
    case kActorStrategyPatrol:
    {
        ActorGoal* const goal = actorMind_AppendGoal(mind, kActorGoalWalkAroundCourse);
        ActorGoal_Param<float>(goal, 0x18) = 1.0f;
        ActorGoal_Param<float>(goal, 0x1C) = 0.0f;
        ActorGoal_Param<float>(goal, 0x28) = self->offPathLimit;
        if (body->physicsKind == 1 && !Flag(body, kActorBodyFlagSupressAttackReactions) &&
            std::none_of(std::begin(body->invulnerableCounts), std::end(body->invulnerableCounts), [](uint8_t count) { return count != 0; }))
            actorBody_AddInvulnerability(body, 63);
        if (self->raceSpeed != 0.0f)
        {
            const float speed = self->raceSpeed * kMetresPerMile;
            body->runSpeed = speed;
            body->swimSpeed = speed;
            body->surfaceSwimSpeed = speed;
            body->flySpeed = speed;
        }
        banjoactorStrategy_SetIndicator(self, entity->strategyIndicator);
        break;
    }
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x82490838
static void entityStrategyRacer_OnLeave(Object* object, int32_t old, int32_t)
{
    auto* const self = static_cast<RacerStrategy*>(object);
    if (old == kActorStrategyNavigateCourse || old == kActorStrategyPatrol)
        banjoactorStrategy_RemoveIndicator(self);
    else
        LeaveState(self, old);
}

// 0x82256AF0
const ObjectClass* EntityStrategyRacer_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyRacer_GetSize, entityStrategyRacer_Init, entityStrategyRacer_Destroy,
         entityStrategyRacer_HandleMessage, nullptr},
        entityStrategyRacer_Step,
        entityStrategyFatOaf_LateStep,
        entityStrategyRacer_OnEnter,
        entityStrategyRacer_OnLeave};
    return &objectClass;
}

// 0x82490908
static void entityStrategyRammer_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                       GameWorld* world)
{
    auto* const self = static_cast<BanjoActorStrategy*>(object);
    banjoactorStrategy_Step(object, mind, body, entity, world);
    if (self->currentStrategy == kActorStrategyAttackFromVehicle)
    {
        if (!mind->target)
            actorStrategy_SetState(self, kActorStrategyFar);
    }
    else if (self->currentStrategy == kActorStrategyFar && FindTarget(self, mind))
    {
        actorStrategy_SetState(self, kActorStrategyAttackFromVehicle);
    }
}

// 0x82490998
static void entityStrategyRammer_OnEnter(Object* object, int32_t state, int32_t old)
{
    auto* const self = static_cast<BanjoActorStrategy*>(object);
    switch (state)
    {
    case kActorStrategyAttackFromVehicle:
        PlayAction(Mind(self), "ram");
        break;
    case kActorStrategyFar:
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x82490878
const ObjectClass* EntityStrategyRammer_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {banjoactorStrategy_GetSize, ObjectClass_ReturnOne, ObjectClass_DoNothing, banjoactorStrategy_HandleMessage,
         nullptr},
        entityStrategyRammer_Step,
        ObjectClass_DoNothing,
        entityStrategyRammer_OnEnter,
        actorStrategy_OnLeave};
    return &objectClass;
}

// 0x82491FD0
static void entityStrategySumo_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(SumoStrategy);
    sizes->paramsSize = sizeof(BanjoActorStrategyParams);
}

// 0x82492340
static void entityStrategySumo_MeasureEdge(SumoStrategy* self)
{
    Entity* const entity = self->entity;
    Vec4 middle;
    if (Flag(entity->body, kActorBodyFlagIsDriver))
    {
        const Entity* const vehicle = Entity_GetParent(entity);
        const Vec4 size = Sub(vehicle->localBoxMax, vehicle->localBoxMin);
        middle = TransformPoint(AddScaled(vehicle->localBoxMin, size, 0.5f), vehicle->transform);
    }
    else
    {
        middle = TransformPoint(entity->capsuleBase, entity->transform);
    }
    self->edgeDistance = self->ringRadius - DistanceXZ(self->ringCentre, middle);
}

// 0x82492078
static void entityStrategySumo_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                     GameWorld* world)
{
    constexpr float kNearEdge = 20.0f;
    constexpr float kAtEdge = 10.0f;
    auto* const self = static_cast<SumoStrategy*>(object);
    entityStrategySumo_MeasureEdge(self);
    banjoactorStrategy_Step(object, mind, body, entity, world);
    switch (self->currentStrategy)
    {
    case kActorStrategyAttackFromVehicle:
        if (!mind->target)
            actorStrategy_SetState(self, kActorStrategyFar);
        else if (self->edgeDistance < kNearEdge &&
                 (self->edgeDistance < kAtEdge || avatar_YawDeltaToTarget(entity, mind->target) > kSumoFacing))
            actorStrategy_SetState(self, kActorStrategyRetreat);
        break;
    case kActorStrategyFar:
        if (FindTarget(self, mind))
            actorStrategy_SetState(self, kActorStrategyAttackFromVehicle);
        break;
    case kActorStrategyRetreat:
        if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    default:
        break;
    }
}

// 0x824921A0
static void entityStrategySumo_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<SumoStrategy*>(object);
    const Entity* const entity = self->entity;
    Entity* const vehicle = entity->ride;
    banjoactorStrategy_HandleMessage(object, message);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgSceneBegin)
    {
        if (const LevelShape* const shape = entity->targetShape)
        {
            if (shape->type <= kLevelShapePolygon)
                self->ringCentre = shape->center;
            Vec4 size;
            LevelShape_GetHalfSizes(shape, &size);
            self->ringRadius = size.x;
        }
        EnsureTargetBox(entity);
        if (vehicle)
            Vehicle_SetUpForStrategy(vehicle, 0);
    }
    else if (type == kObjMsgBanjoSceneVehicleBreakUp &&
             vehicle == static_cast<const WorldMessageObject*>(message)->object)
    {
        Vehicle_SetUpForStrategy(vehicle, 0);
    }
}

// 0x82492260
static void entityStrategySumo_OnEnter(Object* object, int32_t state, int32_t old)
{
    auto* const self = static_cast<SumoStrategy*>(object);
    ActorMind* const mind = Mind(self);
    switch (state)
    {
    case kActorStrategyAttackFromVehicle:
        PlayAction(mind, "sumo_ram");
        break;
    case kActorStrategyFar:
        break;
    case kActorStrategyRetreat:
        DropTarget(mind);
        mind->destinations[mind->destinationIndex] = self->ringCentre;
        mind->unk180[mind->destinationIndex] = 0.0f;
        PlayAction(mind, "sumo_retreat");
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x82491FE8
const ObjectClass* EntityStrategySumo_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategySumo_GetSize, ObjectClass_ReturnOne, ObjectClass_DoNothing, entityStrategySumo_HandleMessage,
         nullptr},
        entityStrategySumo_Step,
        entityStrategyFatOaf_LateStep,
        entityStrategySumo_OnEnter,
        actorStrategy_OnLeave};
    return &objectClass;
}
