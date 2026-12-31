#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "core/inline_array.h"
#include "core/math.h"
#include "game/audio_main.h"
#include "game/avatar_callouts.h"
#include "game/avatar_net_fields.h"
#include "game/avatar_net_objects.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_world_of_sport.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/entity_phantom.h"
#include "game/entity_strategy.h"
#include "game/hud_indicators.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/replay_recorder.h"
#include "game/rope_ends.h"
#include "game/vehicle_core.h"
#include "game/vortex_action.h"

using namespace avatars_misc;

namespace
{
constexpr int32_t kStateScored = 1;
constexpr int32_t kStateRising = 2;
constexpr int32_t kStateToStart = 3;
constexpr int32_t kStateToRest = 4;
constexpr int32_t kStateAtStart = 5;
constexpr int32_t kStateAtRest = 6;
constexpr int32_t kStateRisen = 7;

constexpr float kNear = 0.1f;

// objMsgId_Banjo_Challenge_BeginCollecting, 12 bytes on the Xbox.
struct BeginCollectingMessage : WorldMessage
{
    int32_t indicatorType;       // 0x04, the indicators' type
    HudIndicatorSet* indicators; // 0x08, the objective's indicators
};

EntityAvatarWorldOfSportHoopState& Hoop(Entity* entity)
{
    return entity->worldOfSportHoop;
}

// Whether its move has got it to moveTarget's height, or has run out.
bool HasArrived(const Entity* entity)
{
    const EntityAvatarWorldOfSportHoopState& own = entity->worldOfSportHoop;
    const float distance = entity->position.y - own.moveTarget.y;
    return (distance >= -kNear && distance < kNear) || own.moveTimeLeft == 0.0f;
}

// Whether a whole move has gone by with it still no higher than it started.
bool HasStayedDown(const Entity* entity)
{
    const EntityAvatarWorldOfSportHoopState& own = entity->worldOfSportHoop;
    return !(entity->position.y > own.startPosition.y + kNear) && !(own.stateTime <= own.moveTime);
}

void ClearEntries(const EntityAvatarWorldOfSportHoopState& own)
{
    auto* const end = InlineArray_End<WorldOfSportHoopEntry>(own.scoredBalls);
    for (auto* entry = InlineArray_Begin<WorldOfSportHoopEntry>(own.scoredBalls); entry < end; ++entry)
    {
        entry->isInside = 0;
        entry->canBeReported = 0;
    }
}
} // namespace

// 0x82433A08
void EntityAvatarWorldOfSportHoop_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarWorldOfSportHoopParams);
}

// 0x82433A20
const ObjectClass* EntityAvatarWorldOfSportHoop_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarWorldOfSportHoop_GetSize;
        table.init = EntityAvatarWorldOfSportHoop_Init;
        table.destroy = EntityAvatarWorldOfSportHoop_Destroy;
        table.handleMessage = EntityAvatarWorldOfSportHoop_HandleMessage;
        table.createNetObject = EntityAvatarWorldOfSportHoop_CreateNetObject;
        table.step = EntityAvatarWorldOfSportHoop_Step;
        table.stepAfterPhysics = EntityAvatarWorldOfSportHoop_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82433AC0. It never sets moveDownTime, the time state 4's move takes.
int32_t EntityAvatarWorldOfSportHoop_Init(Object* object, const ObjCreateParams* createParams)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarWorldOfSportHoopState& own = Hoop(entity);
    const auto* const params = static_cast<const EntityAvatarWorldOfSportHoopParams*>(createParams);
    own.moveTime = params->moveTime;
    own.scoreRadius = params->scoreRadius;
    own.score = 0;
    own.scoreLength = params->scoreLength;
    own.risePerPoint = params->risePerPoint;
    own.ballType = ObjType_FindByName(params->ballTypeName);
    own.maxRise = params->maxRise;
    own.needsNewTarget = 1;
    own.riseDelay = params->riseDelay;
    own.wantsNextState = 0;
    if (own.state != kStateAtStart)
        EntityAvatarWorldOfSportHoop_SetState(entity, kStateAtStart);
    own.wantsNextState = 0;
    own.unk58 = 0.0f;
    own.hoverCue = params->hoverCue;
    own.riseCue = params->riseCue;
    InlineArray_Init(&own.scoredBalls, sizeof(WorldOfSportHoopEntry), 5, 0);
    InlineArray_Init(&own.hoverSounds, sizeof(WorldOfSportHoopSound), 8, 0);
    own.startPosition = entity->position;
    own.startRotation = entity->rotation;
    own.unk90 = entity->position;
    own.moveTarget = entity->position;
    own.moveStart = entity->position;
    own.restPosition = entity->position;
    entity->keepsFollowingNet = 1;
    return 1;
}

// 0x82433BD8
void EntityAvatarWorldOfSportHoop_Destroy(Object* object)
{
    InlineArray_Free(&Hoop(AsEntity(object)).scoredBalls);
}

// 0x82433BE0
void EntityAvatarWorldOfSportHoop_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarWorldOfSportHoopState& own = Hoop(entity);
    own.stateTime += entity->frameTime;
    own.moveTimeLeft = std::fmax(own.moveTimeLeft - entity->frameTime, 0.0f);
    MultiplayerObject* const net = entity->netObject;
    if (net && net->linkedObject)
    {
        int32_t& score = Hoop(AsEntity(net->linkedObject)).score;
        NetField* const field = &static_cast<BallNetFields*>(net->fields)->lastContactId;
        if (NetObj_IsLocal(net))
            NetField_SetByteInRange(field, static_cast<uint8_t>(score));
        else
            score = static_cast<uint8_t>(field->GetLocalValue());
    }
    avatar_Step(entity, world);
}

// 0x82433CA8
void EntityAvatarWorldOfSportHoop_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarWorldOfSportHoopState& own = Hoop(entity);
    ClearEntries(own);
    int32_t next = own.state;
    switch (own.state)
    {
    case kStateScored:
        if (!(own.riseDelayLeft > 0.0f))
            break;
        own.riseDelayLeft = std::fmax(own.riseDelayLeft - entity->frameTime, 0.0f);
        if (own.riseDelayLeft == 0.0f)
        {
            const float limit = own.startPosition.y + own.maxRise;
            own.moveTarget = Vec4_AddScaled(own.startPosition, kUnitY, static_cast<float>(own.score) * own.risePerPoint);
            if (own.moveTarget.y < limit)
            {
                own.moveTimeLeft += own.moveTime;
                own.moveDuration += own.moveTime;
            }
            own.moveTarget.y = std::fmin(own.moveTarget.y, limit);
            next = kStateRising;
        }
        break;
    case kStateRising:
        if (HasStayedDown(entity))
            next = kStateAtStart;
        else if (HasArrived(entity) && own.riseDelayLeft == 0.0f)
            next = kStateRisen;
        break;
    case kStateToStart:
        if (HasStayedDown(entity))
            next = kStateAtStart;
        break;
    case kStateToRest:
        if (HasArrived(entity))
            next = kStateAtRest;
        break;
    case kStateAtStart:
        if (own.wantsNextState)
            next = kStateToRest;
        break;
    case kStateAtRest:
        if (own.wantsNextState)
            next = kStateToStart;
        break;
    }
    if (next != own.state)
    {
        own.wantsNextState = 0;
        EntityAvatarWorldOfSportHoop_SetState(entity, next);
    }

    EntityAvatarWorldOfSportHoop_CollectBallsInside(entity);
    EntityAvatarWorldOfSportHoop_ScoreBalls(entity);
    if (vehicle_core::IsLocal(entity))
    {
        const float time = std::fmax(own.moveTimeLeft, 1.0f);
        own.needsNewTarget = 0;
        entity->stopsActuator = 1;
        entity->holdsTarget = 0;
        entity->hasNewTarget = 1;
        entity->targetLinearSmoothing = 0.7f;
        entity->movesToTarget = 1;
        entity->targetLinearDamping = 0.94f;
        entity->turnsToTarget = 1;
        entity->targetAngularDamping = 0.94f;
        entity->targetLinearPeriod = time;
        entity->targetTorqueSmoothing = 0.7f;
        entity->targetAngularPeriod = time;
        entity->targetPosition = own.moveTarget;
        entity->targetRotation = own.startRotation;
    }

    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    auto* const end = InlineArray_End<WorldOfSportHoopSound>(own.hoverSounds);
    for (auto* sound = InlineArray_Begin<WorldOfSportHoopSound>(own.hoverSounds); sound < end; ++sound)
    {
        const Vec4 position = Vec4_Through(sound->position, entity->transform);
        const Vec4 direction = Vector3_RotateByEuler(angles, sound->direction);
        AudioEmitter_SetPosition(&sound->emitter, &position);
        Audio_SetSoundDirection(sound->emitter.emitter, &direction.x);
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x82434110
void EntityAvatarWorldOfSportHoop_HandleMessage(Object* object, void* message)
{
    constexpr uint16_t kRingNode = 19;
    Entity* const entity = AsEntity(object);
    EntityAvatarWorldOfSportHoopState& own = Hoop(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        EntityPhantom_DropEntity(&own.scorePhantom, removed);
        if (removed != entity)
            break;
        if (HavokAction_World(own.hoverAction))
        {
            WorldPhysics_RemoveAction(&entity->world->physics, own.hoverAction);
            hkpArrayAction_RemoveEntity(own.hoverAction, entity->rigidBody);
            HavokReferencedObject_RemoveReference(own.hoverAction);
        }
        EntityPhantom_TearDown(&own.scorePhantom);
        auto* const end = InlineArray_End<WorldOfSportHoopSound>(own.hoverSounds);
        for (auto* sound = InlineArray_Begin<WorldOfSportHoopSound>(own.hoverSounds); sound < end; ++sound)
            AudioEmitter_Release(&sound->emitter, true, 0);
        InlineArray_Free(&own.hoverSounds);
        break;
    }
    case kObjMsgSceneBegin:
    {
        EntityPhantom_SetUpCylinder(&own.scorePhantom, entity, -own.scoreLength, own.scoreRadius, avatar_FindModelNodeById(entity, kRingNode),
                             nullptr, 0, 2);
        EntityPhantom_AddToWorld(&own.scorePhantom);
        const Vec4 position = HavokEntity_CenterOfMass(entity->rigidBody);
        own.startPosition = position;
        own.unk90 = position;
        own.moveTarget = position;
        own.moveStart = position;
        own.restPosition = position;
        own.hoverAction = BasketballHoopAction_New();
        hkpArrayAction_AddEntity(own.hoverAction, entity->rigidBody);
        AddAction(&entity->world->physics, own.hoverAction);
        EntityAvatarWorldOfSportHoop_CollectHoverEffectLocators(entity);
        EntityAvatarWorldOfSportHoop_SetHoverBoostEffects(entity, 0);
        break;
    }
    case kObjMsgBanjoAvatarStickyBallCheckAttach:
        static_cast<WorldMessageStickyBallCheckAttach*>(message)->mayStick = 0;
        break;
    case kMsgBanjoChallengeStart:
    case kMsgBanjoChallengeNotifyFinish:
    {
        if (!InChallenge(entity))
            break;
        const int32_t state =
            static_cast<const WorldMessage*>(message)->type == kMsgBanjoChallengeStart ? kStateToRest : kStateToStart;
        own.wantsNextState = 0;
        if (own.state != state)
            EntityAvatarWorldOfSportHoop_SetState(entity, state);
        break;
    }
    case kObjMsgBanjoChallengeBeginCollecting:
    {
        const auto* const begin = static_cast<const BeginCollectingMessage*>(message);
        if (InChallenge(entity) && begin->indicatorType)
            HudIndicators_AddForLocalPlayers(entity, begin->indicators, begin->indicatorType, nullptr);
        return;
    }
    }
    avatar_HandleMessage(object, message);
}

// 0x824344B0
int32_t EntityAvatarWorldOfSportHoop_SetState(Entity* entity, int32_t state)
{
    constexpr int32_t kCalloutToRest = 187;
    constexpr int32_t kCalloutStop = 188;
    constexpr int32_t kCalloutToStart = 238;
    EntityAvatarWorldOfSportHoopState& own = Hoop(entity);
    switch (state)
    {
    case 0:
    case kStateRisen:
        Entity_RunCallouts(entity, kCalloutStop, nullptr);
        EntityAvatarWorldOfSportHoop_SetHoverBoostEffects(entity, 0);
        break;
    case kStateScored:
        own.riseDelayLeft = own.riseDelay;
        break;
    case kStateRising:
        EntityAvatarWorldOfSportHoop_SetHoverBoostEffects(entity, 1);
        break;
    case kStateToStart:
        EntityAvatarWorldOfSportHoop_StartMoveToHeight(entity, own.startPosition.y, own.moveTime);
        Entity_RunCallouts(entity, kCalloutToStart, nullptr);
        EntityAvatarWorldOfSportHoop_SetHoverBoostEffects(entity, 1);
        break;
    case kStateToRest:
        EntityAvatarWorldOfSportHoop_StartMoveToHeight(entity, own.restPosition.y, own.moveDownTime);
        Entity_RunCallouts(entity, kCalloutToRest, nullptr);
        EntityAvatarWorldOfSportHoop_SetHoverBoostEffects(entity, 0);
        break;
    }
    own.state = state;
    own.stateTime = 0.0f;
    return 1;
}

// 0x82434588
void EntityAvatarWorldOfSportHoop_StartMoveToHeight(Entity* entity, float y, float time)
{
    if (!vehicle_core::IsLocal(entity))
        return;
    EntityAvatarWorldOfSportHoopState& own = Hoop(entity);
    own.moveTimeLeft = time;
    own.moveDuration = time;
    own.moveTarget = own.startPosition;
    own.moveTarget.y = y;
    own.moveStart = entity->position;
    entity->hasNewTarget = 0;
    entity->stopsActuator = 1;
    entity->holdsTarget = 0;
    own.needsNewTarget = 1;
}

// 0x82434638
void EntityAvatarWorldOfSportHoop_CollectBallsInside(Entity* entity)
{
    EntityAvatarWorldOfSportHoopState& own = Hoop(entity);
    EntityPhantom_Update(&own.scorePhantom, nullptr, nullptr);
    ClearEntries(own);
    Entity** const end = InlineArray_End<Entity*>(own.scorePhantom.entities);
    for (Entity** it = InlineArray_Begin<Entity*>(own.scorePhantom.entities); it < end; ++it)
    {
        Entity* const ball = *it;
        if (ball->tag != own.ballType)
            continue;
        auto* entry = InlineArray_Begin<WorldOfSportHoopEntry>(own.scoredBalls);
        auto* const entriesEnd = InlineArray_End<WorldOfSportHoopEntry>(own.scoredBalls);
        while (entry < entriesEnd && entry->ball != ball)
            ++entry;
        if (entry >= entriesEnd)
        {
            entry = static_cast<WorldOfSportHoopEntry*>(InlineArray_Push(&own.scoredBalls));
            entry->ball = ball;
            entry->canScore = 1;
        }
        entry->timeSinceEntry = 0.0f;
        entry->isInside = 1;
        entry->canBeReported = 1;
    }
}

// 0x824347A0
void EntityAvatarWorldOfSportHoop_ScoreBalls(Entity* entity)
{
    constexpr float kForgetTime = 5.0f;
    EntityAvatarWorldOfSportHoopState& own = Hoop(entity);
    const float step = entity->frameTime;
    auto* const end = InlineArray_End<WorldOfSportHoopEntry>(own.scoredBalls);
    for (auto* entry = InlineArray_Begin<WorldOfSportHoopEntry>(own.scoredBalls); entry < end; ++entry)
    {
        entry->timeSinceEntry += step;
        if (entry->timeSinceEntry > kForgetTime)
            entry->canScore = 1;
        if (!entry->canScore || !entry->isInside)
            continue;
        ++own.score;
        entry->canScore = 0;
        if (entry->ball && entry->canBeReported)
        {
            WorldMessageCollectedObject collected;
            WorldMessage_Init(&collected, kObjMsgBanjoChallengeCollectedObject);
            collected.object = reinterpret_cast<WorldEntityObject*>(entry->ball);
            collected.collector = nullptr;
            collected.region = nullptr;
            collected.vanishes = 0;
            collected.wasCounted = 0;
            WorldMessages_Post(entity->world, &collected);
            entry->canBeReported = 0;
        }
        own.wantsNextState = 0;
        if (own.state != kStateScored)
            EntityAvatarWorldOfSportHoop_SetState(entity, kStateScored);
    }
}

// 0x824348A8
void EntityAvatarWorldOfSportHoop_SetHoverBoostEffects(Entity* entity, int32_t boost)
{
    constexpr int32_t kLoopSlot = 4;
    EntityAvatarWorldOfSportHoopState& own = Hoop(entity);
    const char* const shown = boost ? "boostEffect" : "hoverEffect";
    const char* const hidden = boost == 1 ? "hoverEffect" : "boostEffect";
    GameWorld* const world = entity->world;
    if (entity->model && world->effectManager)
    {
        const ModelInstanceEffects* const locators = &Model(entity)->effects;
        for (Effect* effect = LocatorList_FindByName(locators, shown); effect;
             effect = LocatorList_FindNextByName(locators, shown, effect))
            Effect_Activate(effect);
        for (Effect* effect = LocatorList_FindByName(locators, hidden); effect;
             effect = LocatorList_FindNextByName(locators, hidden, effect))
            Effect_Deactivate(effect);
    }

    const AssetId* const cue = boost == 1 ? &own.riseCue : &own.hoverCue;
    if (!*cue)
        return;
    auto* const end = InlineArray_End<WorldOfSportHoopSound>(own.hoverSounds);
    for (auto* sound = InlineArray_Begin<WorldOfSportHoopSound>(own.hoverSounds); sound < end; ++sound)
    {
        const Vec4 position = Vec4_Through(sound->position, entity->transform);
        AudioEmitter_PlayCue(&world->audioWorkspace, &sound->emitter, cue, nullptr, kLoopSlot, &position, nullptr, 1.0f);
    }
}

// 0x82434AA0
void EntityAvatarWorldOfSportHoop_CollectHoverEffectLocators(Entity* entity)
{
    if (!entity->model || !entity->world->effectManager)
        return;
    const ModelInstanceEffects* const locators = &Model(entity)->effects;
    for (Effect* locator = LocatorList_FindByName(locators, "hoverEffect"); locator;
         locator = LocatorList_FindNextByName(locators, "hoverEffect", locator))
    {
        auto* const sound = static_cast<WorldOfSportHoopSound*>(InlineArray_Push(&Hoop(entity).hoverSounds));
        std::memset(sound, 0, sizeof(*sound));
        sound->emitter = {nullptr, UINT32_MAX, -1};
        sound->position = locator->position;
        sound->direction = locator->axis;
    }
}

// 0x82434B58
MultiplayerObject* EntityAvatarWorldOfSportHoop_CreateNetObject(MultiplayerSession* party)
{
    return EntityAvatarHoopNetObj_New(party);
}
