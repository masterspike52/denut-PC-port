#include "game/actor.h"

#include <algorithm>
#include <iterator>

#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/jobs.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/actor_body.h"
#include "game/actor_drone.h"
#include "game/actor_mind.h"
#include "game/actor_net_object.h"
#include "game/actor_parts.h"
#include "game/actor_physics.h"
#include "game/actor_strategy.h"
#include "game/anim_layers.h"
#include "game/animation.h"
#include "game/app.h"
#include "game/avatar_navigation.h"
#include "game/avatar_net_object.h"
#include "game/avatar_step.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/input.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/multiplayer.h"
#include "game/player_camera.h"
#include "game/replay_events.h"
#include "game/scene_control_common.h"
#include "game/script_conditions.h"
#include "game/state_attack.h"
#include "game/state_common.h"
#include "game/vehicle_messages.h"

using actor_state::IsLocal;
using actor_state::StateAnimationEventMessage;
using actor_state::StateEntityMessage;

namespace
{
constexpr int32_t kMsgAvatarPhysicalListRemove = 50;
constexpr int32_t kMsgAvatarPhysicalListReturn = 51;
constexpr int32_t kMsgAvatarPhysicalListReturnDefault = 52;
constexpr int32_t kMsgAvatarRequestCameraCylinder = 54;
constexpr int32_t kMsgAvatarVisibleListRemove = 65;
constexpr int32_t kMsgAvatarVisibleListReturn = 66;
constexpr int32_t kReplayKindActor = 17;

constexpr uint32_t kFlagPhysicalListRemoved = 0x63; // bits of ActorBodyFlags's flags96
constexpr uint32_t kFlagVisibleListRemoved = 0x62;
constexpr uint8_t kBodyIgnorePathFinding = 4; // in its flags8

constexpr int32_t kModelValues = 6;
constexpr int32_t kFirstModelValue = 5;
constexpr int32_t kHolderActor = 3; // NavigationHolder::kind
constexpr float kButtonIdle = 5.0f;

// WorldPad::kind.
constexpr int32_t kPadScene = 1;
constexpr int32_t kPadActor = 2;
constexpr int32_t kPadUser = 3;
constexpr int32_t kPadMerged = 4;
constexpr int32_t kPad5 = 5;

constexpr uint32_t kGridTypeActor = 2; // ObjectGridEntry::typeBits
constexpr uint32_t kShapeSearch = 2;    // LevelShape::flags
constexpr uint32_t kShapeKeepOut = 4;
constexpr uint32_t kShapeInGame = 0x80000;
constexpr uint8_t kRigidBody = 1; // ActorBody::physicsKind
constexpr int32_t kStateAppear = 69;

struct MessageWord : WorldMessage // the ones with one word, 8 bytes on the Xbox
{
    int32_t value;
};
struct MessageCameraCylinder : WorldMessage // objMsgId_Avatar_RequestCameraCylinder, 12 bytes on the Xbox
{
    int32_t isAnswered;    // 0x04, the answer
    TargetShape* cylinder; // 0x08, filled in
};

template <typename T>
const T* ClassOf(const Object* object)
{
    return static_cast<const T*>(object->objectClass);
}

void SendTo(Object* object, void* message)
{
    object->objectClass->handleMessage(object, message);
}

template <typename T>
void Destroy(T*& object)
{
    if (!object)
        return;
    Object_DestroyAndFree(object);
    object = nullptr;
}

template <typename T>
T* Make(ObjCreateParams* params)
{
    Object* const object = Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr);
    Mem_Free(params);
    return static_cast<T*>(object);
}

// A part made once its entity is in a world hears of the world and of its scene's start.
void JoinWorld(Object* part, GameWorld* world)
{
    WorldMessageWorld insert{};
    WorldMessage_Init(&insert, kObjMsgAvatarSceneInsert);
    insert.world = world;
    WorldMessage begin{};
    WorldMessage_Init(&begin, kObjMsgSceneBegin);
    SendTo(part, &insert);
    SendTo(part, &begin);
}

GameWorld* CurrentWorld()
{
    return g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
}

void StorePosition(const Vec4& position, float (&out)[3])
{
    out[0] = position.x;
    out[1] = position.y;
    out[2] = position.z;
}

// The state its body's current one wants to change to.
void FollowState(Entity* entity, ActorBody* body)
{
    if (!IsLocal(entity))
        return;
    const auto* const state = reinterpret_cast<const ActorState*>(body->stateObject);
    if (state && state->nextState)
        actorBody_ChangeState(body, state->nextState);
}

bool ShapeContains(const LevelShape* shape, const Vec4* point)
{
    float distance;
    switch (shape->type)
    {
    case kLevelShapeCylinder:
        return LevelShape_CylinderContainsPoint(shape, point, &distance) != 0;
    case kLevelShapeBox:
        return LevelShape_BoxContainsPoint(shape, point, &distance) != 0;
    case kLevelShapePolygon:
        return LevelShape_PolygonContainsPoint(shape, point, true) != 0;
    default:
        return false;
    }
}

template <typename T>
void RemoveEntity(InlineArray* array, const Entity* entity)
{
    for (T* entry = InlineArray_Begin<T>(*array); entry < InlineArray_End<T>(*array); ++entry)
    {
        if (reinterpret_cast<const void*>(entry->actor) == entity)
        {
            InlineArray_RemoveUnordered(array, entry);
            return;
        }
    }
}
} // namespace

// 0x8227CCF8
const ActorClass* Actor_GetClass()
{
    static const ActorClass objectClass = [] {
        ActorClass table{};
        actor_InitClass(&table);
        return table;
    }();
    return &objectClass;
}

// 0x8227CD50
void actor_InitClass(ActorClass* objectClass)
{
    avatar_InitClass(objectClass);
    objectClass->getSize = actor_GetSize;
    objectClass->init = actor_Init;
    objectClass->destroy = actor_Destroy;
    objectClass->handleMessage = actor_HandleMessage;
    objectClass->createNetObject = actor_CreateNetObject;
    objectClass->step = actor_Step;
    objectClass->stepAfterPhysics = actor_StepAfterPhysics;
    objectClass->isOtherScared = [](Entity*, const ActorScaredQuery*) -> int32_t { return 0; };
    objectClass->getTarget = [](Entity*) -> TargetBox* { return nullptr; };
}

// 0x8227CCE0
void actor_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(ActorParams);
}

// 0x8227CDE8
MultiplayerObject* actor_CreateNetObject(MultiplayerSession* party)
{
    return ActorNetObj_New(party);
}

// 0x8227D190
int32_t actor_Init(Object* object, const ObjCreateParams* createParams)
{
    auto* const entity = reinterpret_cast<Entity*>(object);
    const auto* const params = static_cast<const ActorParams*>(createParams);
    entity->entityKind = static_cast<uint8_t>(params->actorKind);
    entity->navigationPlace = static_cast<uint8_t>(params->navigationPlace);
    entity->unkBE2[0] = static_cast<uint8_t>(params->unk1C8);
    entity->unkBE2[1] = static_cast<uint8_t>(params->unk1CC);
    entity->hasTouchedTarget = 0;
    entity->player = nullptr;
    entity->isEnabled = 1;
    entity->wasEnabled = 1;
    entity->actorFlags = params->actorFlags;

    int32_t boxKind = 1;
    if (entity->entityKind == 1)
        boxKind = 4;
    else if (entity->entityKind == 2 || entity->entityKind == 4)
        boxKind = 2;
    if (entity->targetBox)
        entity->targetBox->allegiance = boxKind;
    entity->targetKind = boxKind;
    entity->isPlayerNear = 1;

    for (int32_t i = 0; i < kModelValues; ++i)
    {
        if (params->modelValues[i])
            Entity_SetModelValue(entity, static_cast<uint8_t>(kFirstModelValue + i), params->modelValues[i], false);
    }
    StorePosition(entity->position, entity->placedPosition);
    Entity_GetWorldAngles(entity, entity->placedAngles);
    entity->droneKind = params->droneIdleKind;
    entity->droneWait = scene_control::Random() * 0.5f;
    entity->targetShape = nullptr;
    entity->typeShape = nullptr;
    entity->avoidedShape = nullptr;
    std::fill(std::begin(entity->buttonTimes), std::end(entity->buttonTimes), kButtonIdle);
    Entity_SetUsesRootMotion(entity, 0);

    Destroy(entity->body);
    if (params->bodyAsset)
    {
        auto* const body = static_cast<ActorBodyParams*>(Asset_AllocCopy(&params->bodyAsset));
        body->entity = Caff_Address(entity);
        entity->body = Make<ActorBody>(body);
    }
    if (params->mindAsset)
        actor_SetMind(entity, &params->mindAsset);
    actor_SetSceneMode(entity, IsLocal(entity) ? kPadScene : kPadActor);
    if (entity->mind && params->strategyAsset)
    {
        actor_SetStrategy(entity, &params->strategyAsset,
                                 reinterpret_cast<GameWorld*>(Caff_Pointer(params->worldAddress)));
    }

    entity->gridEntry.typeBits |= kGridTypeActor;
    entity->isDialogOver = 1;
    if (entity->navigation && entity->navigation->holder && entity->navigation->holder->kind == kHolderActor)
    {
        NavigationWalk* const navigation = entity->navigation->holder->walk;
        navigation->boundsKind = params->navigationBoundsKind;
        navigation->boundsMargin = params->navigationBoundsMargin;
    }
    return 1;
}

// 0x8227D490
void actor_Destroy(Object* object)
{
    auto* const entity = reinterpret_cast<Entity*>(object);
    PlayerCamera_Destroy(&entity->camera);
    if (entity->droneActions)
    {
        Mem_Free(entity->droneActions);
        entity->droneActions = nullptr;
    }
    entity->isDroneDone = 0;
    Destroy(entity->strategy);
    if (entity->mind)
        actorMind_ClearGoals(entity->mind, nullptr);
    Destroy(entity->mind);
    actor_SetSceneMode(entity, 0);
    Destroy(entity->body);
    if (entity->syncEntry)
        ActorSync_Unregister(entity->syncEntry);
    entity->syncEntry = nullptr;
    entity->targetShape = nullptr;
    entity->typeShape = nullptr;
    entity->avoidedShape = nullptr;
    SceneTable_ForEach(g_app->sceneTable, UIScene_CloseIfOfWorld, entity);
}

// 0x82224FB8
void actor_HandleMessage(Object* object, void* message)
{
    auto* const entity = reinterpret_cast<Entity*>(object);
    ActorBody* const body = entity->body;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarAnimationEvent:
    {
        constexpr uint16_t kEventFadeOut = 5;
        const auto* const event = static_cast<const StateAnimationEventMessage*>(message);
        if (event->event->type == kEventFadeOut)
        {
            const float length = Actor_GetAnimSlotDuration(entity, event->index);
            Avatar_FadeOutAnimLayer(entity, event->index, (1.0f - event->time) * length, 1);
        }
        break;
    }
    case kObjMsgAvatarEscapedBackground:
        actor_SendToParts(entity, message);
        return;
    case kMsgAvatarPhysicalListRemove:
        Entity_RemoveFromPhysicalList(entity, true);
        actor_state::SetFlag(body, kFlagPhysicalListRemoved);
        break;
    case kMsgAvatarPhysicalListReturn:
        Entity_ReturnToPhysicalList(entity, static_cast<const MessageWord*>(message)->value);
        actor_state::ClearFlag(body, kFlagPhysicalListRemoved);
        break;
    case kMsgAvatarPhysicalListReturnDefault:
        Entity_ReturnToPhysicalList(entity, entity->savedQueryMask);
        actor_state::ClearFlag(body, kFlagPhysicalListRemoved);
        break;
    case kMsgAvatarRequestCameraCylinder:
    {
        auto* const cylinder = static_cast<MessageCameraCylinder*>(message);
        actorBody_GetTargetShape(body, cylinder->cylinder);
        cylinder->isAnswered = 1;
        return;
    }
    case kObjMsgAvatarSceneInsert:
    {
        GameWorld* const world = static_cast<const WorldMessageWorld*>(message)->world;
        avatar_HandleMessage(object, message);
        actor_RegisterInWorld(entity, world);
        actor_SendToParts(entity, message);
        StateEntityMessage inserted{};
        WorldMessage_Init(&inserted, scene_control::kObjMsgSceneActorInserted);
        inserted.entity = entity;
        WorldMessages_Post(world, &inserted);
        return;
    }
    case kMsgAvatarVisibleListRemove:
        Entity_RemoveFromVisibleList(entity);
        actor_state::SetFlag(body, kFlagVisibleListRemoved);
        break;
    case kMsgAvatarVisibleListReturn:
        Entity_ReturnToVisibleList(entity);
        actor_state::ClearFlag(body, kFlagVisibleListRemoved);
        break;
    case kVehicleMsgSceneReplayCreateFunctional:
        static_cast<MessageWord*>(message)->value = kReplayKindActor;
        return;
    case kObjMsgSceneAvatarRemoved:
    {
        const auto* const removed = static_cast<const WorldMessageAvatarInserted*>(message);
        if (removed->object == entity)
        {
            RemoveEntity<WorldActorEntry>(&removed->world->actorArray, entity);
            RemoveEntity<WorldPlayerActor>(&removed->world->playerActorArray, entity);
            entity->isInWorldArrays[0] = 0;
            entity->isInWorldArrays[1] = 0;
            actor_SetSceneMode(entity, 0);
        }
        actor_SendToParts(entity, message);
        avatar_HandleMessage(object, message);
        return;
    }
    case kObjMsgSceneBegin:
        actor_OnSceneBegin(entity);
        break;
    case kObjMsgSceneEnd:
        while (entity->droneActions)
            Entity_PopDroneAction(entity);
        actorBody_DropStateAndMove(body);
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
    actor_SendToParts(entity, message);
}

// 0x8221A3B0
void actor_Step(Entity* entity, GameWorld* world)
{
    ActorStrategy* const strategy = entity->strategy;
    ActorMind* const mind = entity->mind;
    ActorBody* const body = entity->body;
    const auto* const bodyClass = ClassOf<ActorBodyClass>(body);

    actor_StepPad(entity);
    if (body->physicsKind == kRigidBody)
        actorBody_UpdateFloorContact(body);
    else if (!body->physicsKind && body->capsule)
        actorBody_SortCapsuleContacts(body->capsule);
    if (strategy)
        ClassOf<ActorStrategyClass>(strategy)->step(strategy, mind, body, entity, world);
    if (mind)
        ClassOf<ActorMindClass>(mind)->step(mind, body, entity, world, entity->pad);
    Entity_StepAnimPlayer(entity);

    const bool ignoresPad = body->noInputThisStep || body->noInputCount || body->noInputTime > 0.0f;
    WorldPad* const pad = ignoresPad && !Entity_GetDroneActionKind(entity) ? world->fixedPad : entity->pad;
    bodyClass->step(body, entity, world, pad);
    if (entity->isDialogOver)
        avatar_UpdateVisibilityAndPulse(entity);
    else
        entity->isVisible = -1;
    Entity_PoseModel(entity, world);
    FollowState(entity, body);

    if (g_isOnline && entity->wasEnabled != entity->isEnabled && world)
    {
        if (!entity->isEnabled)
        {
            actorBody_ChangeState(body, kStateAppear);
            entity->wasEnabled = entity->isEnabled;
        }
        else if (entity->isEnabled == 1)
        {
            entity->wasEnabled = 1;
        }
    }
    if (entity->netObject)
        ActorNetObj_Step(entity->netObject);
    if (body->capsule)
    {
        const float t = entity->frameTime;
        Vec4& origin = entity->rotationOrigin;
        const Vec4& goal = entity->swimOriginOffset;
        origin = Vec4{origin.x + (goal.x - origin.x) * t, origin.y + (goal.y - origin.y) * t,
                      origin.z + (goal.z - origin.z) * t, origin.w + (goal.w - origin.w) * t};
    }
    avatar_UpdateAttachedFx(entity, world);
    avatar_UpdateModelAndTint(entity);
    bodyClass->endStep(body, entity, world);
    body->noInputThisStep = 0;
    entity->blockedButtons = 0;
    avatar_StepNavigation(entity, (body->flags->flags8 & kBodyIgnorePathFinding) ? 1 : 0);
    Entity_UpdateCollisionSoundsAndEffects(entity);
    entity->age += entity->frameTime;
    ++entity->stepCount;
    avatar_UpdateAmbientLight(entity);
}

// 0x82216278
void actor_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    constexpr int32_t kSteps = 25;
    ActorStrategy* const strategy = entity->strategy;
    ActorMind* const mind = entity->mind;
    ActorBody* const body = entity->body;
    const auto* const bodyClass = ClassOf<ActorBodyClass>(body);
    const Vec4 before = entity->position;

    if (body->capsule && !body->noCollisionCount)
        actorBody_SyncWithCapsule(body->capsule);
    body->wasUnpushed = body->isUnpushed;
    bodyClass->lateStep(body, entity, world);
    if (mind)
        ClassOf<ActorMindClass>(mind)->lateStep(mind, body, entity, world, entity->pad);
    if (strategy)
        ClassOf<ActorStrategyClass>(strategy)->lateStep(strategy, mind, body, entity, world);
    if (body->capsule)
        actorBody_UpdateCarryEffects(body->capsule);
    avatar_StepNetObject(entity);

    auto* const net = static_cast<AvatarNetObj*>(entity->netObject);
    if (net && net->linkedObject && !NetObj_IsLocal(net) && net->TakesTransform())
    {
        const Vec4 velocity = net->velocity;
        Actor_SetVelocity(net->GetEntity()->body, &velocity, true);
    }
    if (body->noCollisionCount)
        bodyClass->moveUncollided(body, entity, world);
    else
        bodyClass->move(body, entity, world);
    if (body->attackPoints)
        actorBody_UpdateAttackPoints(body->entity, body->attackPoints);
    if (body->physicsKind == kRigidBody)
        actorBody_StepMover(body);
    FollowState(entity, body);
    avatar_StepAfterPhysics(entity, world);
    if (net)
        AvatarNetObj_UpdateTouches(net);

    const Vec4& now = entity->position;
    const float moved[3] = {now.x - before.x, now.y - before.y, now.z - before.z};
    body->stoodStill = body->lastMovement[0] == 0.0f && body->lastMovement[1] == 0.0f && body->lastMovement[2] == 0.0f;
    ActorVelocityHistory& speeds = body->velocityHistory;
    for (int i = 0; i < 3; ++i)
    {
        speeds.moved[i] += moved[i];
        body->lastMovement[i] = moved[i];
    }
    speeds.time += body->entity->frameTime;
    constexpr float kLeastTime = 0.9f / kXboxFrameRate;
    if (speeds.time >= kLeastTime)
    {
        for (int i = 0; i < 3; ++i)
            speeds.velocities[speeds.nextIndex][i] = speeds.moved[i] / speeds.time;
        std::fill(std::begin(speeds.moved), std::end(speeds.moved), 0.0f);
        speeds.time = 0.0f;
        if (++speeds.nextIndex >= kSteps)
        {
            speeds.nextIndex = 0;
            speeds.isFull = 1;
        }
    }
    body->entity->wantedPosition = body->entity->position;
    Entity_GetWorldAngles(body->entity, body->rootMotionAngles);
    actorBody_KeepFacing(body);
    std::fill(std::begin(body->targetVelocity), std::end(body->targetVelocity), 0.0f);
}

// 0x82282158
void actor_SetSceneMode(Entity* entity, int32_t mode)
{
    WorldPad*& pad = entity->pad;
    if (pad)
    {
        if (pad->kind == kPadUser || pad->kind == kPad5)
            MultiplayerScene_RemovePad(&entity->world->multiplayerPads, pad);
        else if (pad->kind == kPadMerged)
            World_DetachPad(entity->world, pad);
        pad->destroy(pad);
        pad = nullptr;
    }
    switch (mode)
    {
    case kPadScene:
        WorldPad_CreateScene(&pad);
        break;
    case kPadActor:
        WorldPad_CreateForActor(&pad);
        break;
    case kPadUser:
        WorldPad_CreateForUser(&pad);
        pad->bindProfile(pad, entity->player);
        MultiplayerScene_AddPad(&entity->world->multiplayerPads, pad);
        break;
    default:
        break;
    }
}

// 0x82282038. The Xbox doesn't check for a pad.
void actor_StepPad(Entity* entity)
{
    WorldPad* const pad = entity->pad;
    if (entity->buggyKind || !pad)
        return;
    if (pad->kind == kPadScene || pad->kind == kPadActor)
    {
        for (WorldPad* it = pad; it; it = it->next)
            it->sample(it);
    }
    else if (Entity_GetDroneActionKind(entity))
    {
        pad->reset(pad);
    }
    const PadSample& sample = actor_state::Sample(pad);
    if (sample.leftX * sample.leftX + sample.leftY * sample.leftY < actor_state::kStickIdleSq)
        entity->ignoresStick[0] = 0;
    if (sample.rightX * sample.rightX + sample.rightY * sample.rightY < actor_state::kStickIdleSq)
        entity->ignoresStick[1] = 0;
}

// 0x8227D5F0
void actor_SetMind(Entity* entity, const AssetId* mind)
{
    if (entity->mind)
    {
        actorMind_ClearGoals(entity->mind, nullptr);
        if (entity->world)
        {
            WorldMessage end{};
            WorldMessage_Init(&end, kObjMsgSceneEnd);
            SendTo(entity->mind, &end);
        }
        Destroy(entity->mind);
    }
    if (!mind || !*mind)
        return;
    auto* const params = static_cast<ActorMindParams*>(Asset_AllocCopy(mind));
    params->entity = Caff_Address(entity);
    entity->mind = Make<ActorMind>(params);
    if (entity->world)
        JoinWorld(entity->mind, entity->world);
}

// 0x8227D720
void actor_SetStrategy(Entity* entity, const AssetId* strategy, GameWorld* world)
{
    Destroy(entity->strategy);
    if (entity->mind)
        actorMind_ClearGoals(entity->mind, nullptr);
    if (!strategy || !*strategy)
        return;
    auto* const params = static_cast<ActorStrategyParams*>(Asset_AllocCopy(strategy));
    if (!params)
        return;
    params->worldAddress = Caff_Address(world);
    params->entity = Caff_Address(entity);
    entity->strategy = Make<ActorStrategy>(params);
    if (entity->world)
        JoinWorld(entity->strategy, entity->world);
}

// 0x8227D8A8
void actor_RegisterInWorld(Entity* entity, GameWorld* world)
{
    auto* const entry = static_cast<WorldActorEntry*>(InlineArray_Push(&world->actorArray));
    entry->actor = reinterpret_cast<WorldActorObject*>(entity);
    entry->type = entity->tag;
    entry->kind = entity->entityKind;
    Navigation* const navigation = entity->navigation;
    if (!navigation || !navigation->holder || navigation->holder->kind != kHolderActor)
        return;
    const NavigationSetup* const setup = world->navigation.setup;
    const uint8_t size = entity->body->sizeKind;
    PathEngineShape* shape = setup->shapes[0];
    if (size == 3)
        shape = setup->shapes[1];
    else if (size == 4 || size == 5)
        shape = setup->shapes[2];
    Navigation_PlaceAgent(world, navigation, 0, 0, shape, setup->obstacleSets[3], entity->position);
}

// 0x8227D980
void actor_SendToParts(Entity* entity, void* message)
{
    if (entity->strategy)
        SendTo(entity->strategy, message);
    if (entity->mind)
        SendTo(entity->mind, message);
    if (entity->body)
        SendTo(entity->body, message);
}

// 0x8227DA10
void actor_OnSceneBegin(Entity* entity)
{
    constexpr int kMostShapes = 5;
    GameWorld* const world = entity->world;
    const Vec4 position = entity->position;
    StorePosition(position, entity->placedPosition);
    Entity_GetWorldAngles(entity, entity->placedAngles);

    const uint8_t kind = entity->entityKind;
    const bool searches = kind == 1 || kind == 4 || kind == 5;
    if (!entity->skipsTargetShape && searches)
    {
        const LevelShape* inside[kMostShapes];
        int count = 0;
        for (const LevelShape* shape = world->levelShapes.begin; shape < world->levelShapes.end && count < kMostShapes; ++shape)
        {
            if (ShapeContains(shape, &position))
                inside[count++] = shape;
        }
        const auto wanted = static_cast<int32_t>(entity->wantedShapeId);
        for (int i = 0; i < count; ++i)
        {
            const LevelShape* const shape = inside[i];
            if ((wanted > 0 && wanted != shape->id) || !(shape->flags & kShapeSearch))
                continue;
            if (entity->body->physicsKind == kRigidBody)
            {
                if (kind == 5)
                    continue;
                if (kind == 1 && ((shape->flags & kShapeInGame) != 0) == (entity->gameRef != 0))
                    continue;
            }
            entity->targetShape = shape;
            break;
        }
    }

    if (searches)
    {
        if (const LevelShape* const shape =
                LevelShapes_FindByFlagsContainingPoint(&world->levelShapes, &position, kShapeKeepOut, entity->tag))
            entity->avoidedShape = shape;
    }
    else if (kind == 2 && !entity->isInWorldArrays[1])
    {
        auto* const entry = static_cast<WorldPlayerActor*>(InlineArray_Push(&world->playerActorArray));
        entry->actor = entity;
        entry->type = entity->tag;
        entry->kind = kind;
        entity->isInWorldArrays[1] = 1;
    }
}

// 0x823941B0
void MultiplayerScene_AddPad(MultiplayerPads** scene, WorldPad* pad)
{
    MultiplayerPads* const pads = *scene;
    if (!pads->addedCount)
    {
        String_Printf(pads->name, sizeof(pads->name), "%s (Multi)", "scene multiplayer");
        World_AttachPad(CurrentWorld(), pads->scenePad, pads->name, 0, 0);
    }
    WorldPad* last = pads->scenePad;
    while (last->next)
        last = last->next;
    last->next = pad;
    pad->previous = last;
    pad->next = nullptr;
    pad->getProfile(pad);
    ++pads->addedCount;
}

// 0x82394270
void MultiplayerScene_RemovePad(MultiplayerPads** scene, WorldPad* pad)
{
    MultiplayerPads* const pads = *scene;
    if (pad->previous)
        pad->previous->next = pad->next;
    if (pad->next)
        pad->next->previous = pad->previous;
    pad->previous = nullptr;
    pad->next = nullptr;
    if (pads->addedCount == 1)
        World_DetachPad(CurrentWorld(), pads->scenePad);
    --pads->addedCount;
}
