#include "game/banjoactor.h"

#include <cstring>

#include "core/inline_array.h"
#include "core/math.h"
#include "core/memory.h"
#include "game/actor_body_banjo.h"
#include "game/actor_body_reach.h"
#include "game/actor_drone.h"
#include "game/actor_net_object.h"
#include "game/actor_strategy.h"
#include "game/avatar_callouts.h"
#include "game/avatars_misc_util.h"
#include "game/banjoactor_hit.h"
#include "game/banjoactor_ride.h"
#include "game/blueprint_save.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_sight.h"
#include "game/entity_states.h"
#include "game/entity_strategy.h"
#include "game/game_callback3.h"
#include "game/hud_indicators.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/level_load.h"
#include "game/multiplayer.h"
#include "game/net_message.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/state_common.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_messages.h"
#include "game/world_effects.h"
#include "game/worlds.h"
#include "libraries/havok.h"

using actor_state::ClearFlag;
using actor_state::Flag;
using actor_state::IsLocal;
using actor_state::Send;
using actor_state::StateEntityMessage;

namespace
{
constexpr int32_t kMsgActorDialogPrepare = 76; // objMsgId_Actor_DialogPrepare
constexpr int32_t kMsgBanjoBoltHeadProximity = 239; // objMsgId_Banjo_BoltHead_Proximity
constexpr uint32_t kLocalPlayers = 2;

struct DialogPrepareMessage : WorldMessage // 16 bytes on the Xbox
{
    Entity* other;        // 0x04
    uint16_t elementId;   // 0x08, the level element to stand at
    int32_t staysInPlace; // 0x0C, set, the two face each other where they are
};
struct BoltHeadProximityMessage : WorldMessage // 8 bytes on the Xbox
{
    void* boltHead; // 0x04, its talkTarget
};

Object* AsObject(Entity* entity)
{
    return reinterpret_cast<Object*>(entity);
}

int32_t NextState(ActorBody* body)
{
    return static_cast<const ActorBodyClass*>(body->objectClass)->getStandState(body);
}
void TakeNextState(ActorBody* body)
{
    if (const int32_t state = NextState(body))
        actorBody_ChangeState(body, state);
}

Vec4 TransformPoint(const Vec4& v, const Matrix44& m)
{
    return Vec4{v.x * m.r[0].x + v.y * m.r[1].x + v.z * m.r[2].x + m.r[3].x,
                v.x * m.r[0].y + v.y * m.r[1].y + v.z * m.r[2].y + m.r[3].y,
                v.x * m.r[0].z + v.y * m.r[1].z + v.z * m.r[2].z + m.r[3].z,
                v.x * m.r[0].w + v.y * m.r[1].w + v.z * m.r[2].w + m.r[3].w};
}
Vec4 MiddlePoint(const Entity* entity)
{
    Vec4 point = entity->capsuleBase;
    point.y += entity->capsuleHeight * 0.5f;
    point = TransformPoint(point, entity->transform);
    point.y += entity->modelScale * entity->capsuleHeight * entity->scaleZ * 0.5f;
    return point;
}

float BodyRadius(const ActorBody* body)
{
    return body->entity->modelScale * body->radius * body->entity->scaleZ;
}

void LeaveLevelList(WorldLevel* level, const Entity* entity)
{
    for (auto* entry = InlineArray_Begin<WorldFlier>(level->fliers);
         entry < InlineArray_End<WorldFlier>(level->fliers); ++entry)
    {
        if (entry->entity == entity)
        {
            InlineArray_Remove(&level->fliers, entry);
            return;
        }
    }
}

// Each stands off where the middle between them is, and turns to it.
void PrepareDialog(Entity* entity, const DialogPrepareMessage* message)
{
    constexpr float kGap = 1.5f;
    constexpr int32_t kGoTo = 1;
    constexpr int32_t kLookAt = 21;
    if (!message->staysInPlace)
    {
        if (!message->elementId)
            return;
        const LevelElement* const element = LevelElements_FindById(entity->world->elementLists, message->elementId);
        if (!element)
            return;
        const Vec4 position{element->position[0], element->position[1], element->position[2], 0.0f};
        Entity_MoveToPosition(entity, &position, element->anglesAndScale, 0, 0);
        while (entity->droneActions)
            Entity_PopDroneAction(entity);
        return;
    }

    const Entity* const other = message->other;
    const Vec4& from = entity->position;
    const Vec4 between{other->position.x - from.x, other->position.y - from.y, other->position.z - from.z, 0.0f};
    const Vec4 middle{from.x + between.x * 0.5f, from.y + between.y * 0.5f, from.z + between.z * 0.5f, 0.0f};
    const Vec4 way = Vec3_Normalize(between);
    const auto along = [&](float by) {
        return Vec4{middle.x + way.x * by, middle.y + way.y * by, middle.z + way.z * by, 0.0f};
    };
    const float own = -(BodyRadius(entity->body) + kGap);
    const float theirs = BodyRadius(other->body) + kGap;

    WorldMessageDroneAction action{};
    WorldMessage_Init(&action, kObjMsgActorSetDroneAction);
    action.action = kGoTo;
    action.position = along(own);
    Send(entity, &action);
    action.action = kLookAt;
    action.position = along(theirs);
    Send(entity, &action);
}

// What it does as an object, itself included, leaves the world.
void AvatarRemoved(Entity* entity, WorldMessageAvatarInserted* message)
{
    const void* const object = message->object;
    GameWorld* const world = message->world;
    ActorBody* const body = entity->body;
    if (entity->buggy == object)
        entity->buggy = nullptr;
    if (entity->targetVehicle == object)
        entity->targetVehicle = nullptr;
    if (entity->boardingVehicle == object)
    {
        entity->boardingVehicle = nullptr;
        entity->boardingSeat = nullptr;
        entity->boardingPlace = 0;
        entity->boardingHasSecondPlace = 0;
        entity->boardsAtOnce = 0;
    }
    if (entity->containerVehicle == object)
        entity->containerVehicle = nullptr;
    if (entity->notesBoltHeads)
    {
        if (entity->nearBoltHead == object)
            entity->nearBoltHead = nullptr;
        if (entity->lastBoltHead == object)
            entity->lastBoltHead = nullptr;
        if (entity->seenBoltHead == object)
            entity->seenBoltHead = nullptr;
    }
    if (entity->carriedEntity == object)
    {
        entity->carriedEntity = nullptr;
        actorBody_LetGoOfCarried(body, 1);
    }
    banjoactor_RemoveReachRecords(entity, object, &entity->reachableBodies, 1);
    banjoactor_RemoveReachRecords(entity, object, &entity->reachableVehicles, 0);
    if (entity->ride == object)
    {
        entity->ride = nullptr;
        TakeNextState(body);
    }
    if (entity->wantedVehicle == object)
        entity->wantedVehicle = nullptr;

    actor_HandleMessage(AsObject(entity), message);

    const bool self = object == entity;
    WorldLevel* const level = world->level;
    if (self)
    {
        if (entity->statRow)
        {
            entity->statRow = 0;
            entity->statLevel = nullptr;
        }
        if (entity->reachPhantom)
        {
            hkpWorld_RemovePhantom(world->physics.havokWorld, entity->reachPhantom);
            hkReferencedObject_removeReference(entity->reachPhantom);
            entity->reachPhantom = nullptr;
        }
        if (entity->indicators)
        {
            HudIndicators_DestroySet(&level->indicators, entity->indicators);
            entity->indicators = nullptr;
        }
        if (entity->lookAheadPhantom)
        {
            avatars_misc::FreePhantom(world, entity->lookAheadPhantom);
            entity->lookAheadPhantom = nullptr;
        }
        LeaveLevelList(level, entity);
    }
    else if (entity->indicators)
    {
        HudIndicators_Remove(entity->indicators, entity->player, static_cast<Object*>(message->object), nullptr);
    }

    if (entity->hasPlayerIndicators)
    {
        for (uint32_t slot = 0; slot < kLocalPlayers; ++slot)
        {
            if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
                HudIndicators_Remove(level->indicators.levelSet, player, AsObject(entity), nullptr);
        }
        entity->hasPlayerIndicators = 0;
    }
    if (!self)
        return;
    BlueprintSaveState* const save = entityStateSaveBlueprint_GetState();
    for (uint32_t slot = 0; slot < kLocalPlayers; ++slot)
    {
        if (save->heldEntities[slot] != entity)
            continue;
        Profile* player = entity->player;
        if (!player)
            player = Session_GetLocalPlayerInSlot(slot, false);
        BlueprintSaveState_FreePlayerBlueprint(save, player);
        IngameView_CloseLoadVehicle(player);
    }
}
} // namespace

// 0x823CF830
const ActorClass* Banjoactor_GetClass()
{
    static const ActorClass objectClass = [] {
        ActorClass table{};
        banjoactor_InitClass(&table);
        return table;
    }();
    return &objectClass;
}

// 0x823CF878
void banjoactor_InitClass(ActorClass* objectClass)
{
    actor_InitClass(objectClass);
    objectClass->getSize = banjoactor_GetSize;
    objectClass->init = banjoactor_Init;
    objectClass->destroy = banjoactor_Destroy;
    objectClass->handleMessage = banjoactor_HandleMessage;
    objectClass->createNetObject = banjoactor_CreateNetObject;
    objectClass->step = banjoactor_Step;
    objectClass->stepAfterPhysics = banjoactor_StepAfterPhysics;
    objectClass->isOtherScared = banjoactor_IsOtherScared;
    objectClass->getTarget = banjoactor_GetTarget;
}

// 0x823CF818
void banjoactor_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(BanjoactorParams);
}

// 0x823CF920
MultiplayerObject* banjoactor_CreateNetObject(MultiplayerSession* party)
{
    void* const block = Mem_Alloc(sizeof(BanjoactorNetObj));
    return block ? new (block) BanjoactorNetObj(party) : nullptr;
}

// 0x823D0988
int32_t banjoactor_IsOtherScared(Entity*, const ActorScaredQuery* arg)
{
    return !arg->unk04 && Flag(arg->entity->body, kActorBodyFlagIsScared);
}

// 0x823D09B8
TargetBox* banjoactor_GetTarget(Entity* entity)
{
    return entity->strategy ? actorStrategy_FindAnyTarget(entity->strategy) : nullptr;
}

// 0x823D0788
int32_t banjoactor_Init(Object* object, const ObjCreateParams* createParams)
{
    constexpr int32_t kStateWrenchIt = 154; // the body state it wrenches bolt heads in
    constexpr uint32_t kKeepsContactTriangles = 0x80;
    auto* const entity = reinterpret_cast<Entity*>(object);
    const auto* const params = static_cast<const BanjoactorParams*>(createParams);
    ActorBody* const body = entity->body;
    entity->strategyIndicator = HudIndicators_FindTypeByName(params->indicatorName);
    entity->seatPlaceKind = static_cast<uint8_t>(params->seatKind);
    entity->wantedRiderKind = 1;
    entity->notesBoltHeads = body->states.states && actorBody_FindState(&body->states, kStateWrenchIt);
    entity->statObjectType = ObjType_FindByName(params->statsTypeName);
    InlineArray_Init(&entity->obstacles, sizeof(DriveObstacle), 0, 0);
    entity->makesReachPhantom = body->buddy && body->buddy->phase != 0;
    InlineArray_Init(&entity->reachableBodies, sizeof(ActorReachRecord), 0, 0);
    InlineArray_Init(&entity->reachableVehicles, sizeof(ActorReachRecord), 0, 0);
    entity->netPlayerIndex = -1;
    entity->idleAnimation = -1;
    entity->isOnNavigation = 1;
    entity->hasLivePlayer = params->isLivePlayer != 0;
    entity->fadeStep = 0.050000001f;
    entity->hasPlayerIndicators = 0;
    entity->hologram = nullptr;
    entity->hologramTime = 0x100000000;
    entity->navigationLookDelay = actor_state::Random() + 1.0f;
    entity->collisionFlags |= kKeepsContactTriangles;
    return 1;
}

// 0x823D08F8
void banjoactor_Destroy(Object* object)
{
    auto* const entity = reinterpret_cast<Entity*>(object);
    PlayerSights_Remove(entity);
    InlineArray_Free(&entity->obstacles);
    InlineArray_Free(&entity->reachableBodies);
    InlineArray_Free(&entity->reachableVehicles);
    if (entity->hologram)
    {
        entity->hologram->isStopped = 1;
        entity->hologram = nullptr;
    }
    if (entity->ledgeEdges)
    {
        Mem_Free(entity->ledgeEdges);
        entity->ledgeEdges = nullptr;
    }
    if (entity->rejectedEdges)
    {
        Mem_Free(entity->rejectedEdges);
        entity->rejectedEdges = nullptr;
    }
    if (entity->screenCorruption)
    {
        entity->screenCorruption->isStopped = 1;
        entity->screenCorruption = nullptr;
    }
}

// 0x82225268
void banjoactor_HandleMessage(Object* object, void* data)
{
    auto* const entity = reinterpret_cast<Entity*>(object);
    ActorBody* const body = entity->body;
    switch (static_cast<const WorldMessage*>(data)->type)
    {
    case kObjMsgAvatarFlip:
    {
        constexpr int32_t kStateFlipped = 60;
        constexpr int32_t kCalloutFlip = 159;
        if (!Flag(body, kActorBodyFlagCanBeFlipped))
            break;
        if (!entity->isHeld)
        {
            body->flipper = static_cast<const WorldMessageFlip*>(data)->flipper;
            reinterpret_cast<ActorState*>(body->stateObject)->nextState = kStateFlipped;
            return;
        }
        Entity_RunCallouts(body->entity, kCalloutFlip, nullptr);
        break;
    }
    case kVehicleMsgCheckCollisionFxOverrides:
        if (!body->physicsKind)
        {
            auto* const overrides = static_cast<VehicleMessageFxOverrides*>(data);
            overrides->overridesOwn = 1;
            overrides->playOwn = 0;
            overrides->overridesOther = 1;
            overrides->playOther = overrides->isStrong && !overrides->isScrape;
        }
        break;
    case kObjMsgAvatarSceneInsert:
    {
        const WorldLevel* const level = static_cast<const WorldMessageWorld*>(data)->world->level;
        entity->statRow = WorldLevel_FindStatRow(level, entity->statObjectType ? entity->statObjectType : entity->tag);
        entity->statLevel = level;
        actor_HandleMessage(object, data);
        banjoactor_SetUpReachAndSights(entity);
        return;
    }
    case kObjMsgAvatarMultiPlayerGetControllingPlayerID:
        if (entity->player)
        {
            auto* const player = static_cast<WorldMessageControllingPlayer*>(data);
            player->player = entity->player;
            player->wasAnswered = 1;
            return;
        }
        break;
    case kMsgActorDialogPrepare:
        PrepareDialog(entity, static_cast<const DialogPrepareMessage*>(data));
        break;
    case kMsgActorDieDeleteNotification:
        if (Entity_IsLocalHumanPlayer(entity))
            banjoactor_RemoveAfterDeath(entity);
        break;
    case kMsgActorBodyHavokConstraintBroken:
        Entity_SetCarried(entity, nullptr, nullptr);
        if (body->stateObject)
            reinterpret_cast<ActorState*>(body->stateObject)->nextState = NextState(body);
        else
            TakeNextState(body);
        break;
    case kMsgActorBodyHavokConstraintReattached:
        Entity_SetCarried(entity, nullptr, static_cast<const StateEntityMessage*>(data)->entity);
        break;
    case kObjMsgSceneAvatarRemoved:
        AvatarRemoved(entity, static_cast<WorldMessageAvatarInserted*>(data));
        return;
    case kObjMsgSceneEnd:
        LeaveLevelList(entity->world->level, entity);
        break;
    case kObjMsgSceneRigidBodyRemoved:
        if (void* const removed = static_cast<const WorldMessageRigidBody*>(data)->body)
        {
            banjoactor_RemoveReachRecords(entity, removed, &entity->reachableBodies, 1);
            banjoactor_RemoveReachRecords(entity, removed, &entity->reachableVehicles, 0);
        }
        else
        {
            for (InlineArray* const records : {&entity->reachableBodies, &entity->reachableVehicles})
            {
                records->count = 0;
                records->end = records->data;
            }
        }
        break;
    case kObjMsgEffectGenerateDone:
        if (Flag(body, kActorBodyFlagIsTeleportingToDestination))
        {
            Entity_ReturnToVisibleList(entity);
            ClearFlag(entity->body, kActorBodyFlagIsTeleportingToDestination);
            entity->warpStage = 1;
        }
        break;
    case kObjMsgObjectGetPosition:
        if (const Entity* const buggy = entity->buggy)
        {
            auto* const answer = static_cast<WorldMessagePosition*>(data);
            const Vec4 theirs = answer->wantsMiddle ? MiddlePoint(buggy) : buggy->position;
            const Vec4 own = answer->wantsMiddle ? MiddlePoint(entity) : entity->position;
            answer->position = theirs.y <= own.y ? own : theirs;
            return;
        }
        break;
    case kObjMsgObjectGetHealth:
        if (entity->buggy)
        {
            static_cast<WorldMessageHealth*>(data)->health = entity->buggy->buggyHealth;
            return;
        }
        break;
    case kObjMsgObjectGetControllerPlayerId:
        if (entity->netObject)
        {
            auto* const player = static_cast<WorldMessageControllerPlayer*>(data);
            player->player = Session_FindPlayerByValue(static_cast<ActorNetObj*>(entity->netObject)->GetPlayerValue());
            player->wasAnswered = 1;
            return;
        }
        break;
    case kObjMsgBanjoActorVehiclePostMergeCarryRequest:
    {
        Entity* const carried = static_cast<const StateEntityMessage*>(data)->entity;
        body->pickUpEntity = carried;
        body->pickUpBody = carried->rigidBody;
        banjoactorBody_PickUpWhenAllowed(body);
        break;
    }
    case kVehicleMsgFreeze:
        if (g_isOnline)
        {
            constexpr int32_t kStateFrozen = 65;
            constexpr int32_t kStateFrozenInWater = 66; // and the next in its mode 3
            if (static_cast<const VehicleMessageFreeze*>(data)->notifiesRemotes)
                banjoactor_SendFreezeToParty(entity);
            else if (body)
                banjoactorBody_EnterFrozenState(body, Flag(body, kActorBodyFlagIsWaterBased)
                                                   ? kStateFrozenInWater + (body->bodyMode == 3)
                                                   : kStateFrozen);
        }
        break;
    case kMsgBanjoBoltHeadProximity:
        if (entity->notesBoltHeads)
            entity->nearBoltHead = static_cast<const BoltHeadProximityMessage*>(data)->boltHead;
        break;
    case kObjMsgBanjoSceneVehicleMerge:
    {
        auto* const merge = static_cast<VehicleMessageBreakUp*>(data);
        if (merge->vehicle == entity->carriedEntity)
            actorBody_LetGoOfCarried(body, 0);
        else if (merge->mergeTarget == entity->carriedEntity)
            merge->newVehicle = entity;
        break;
    }
    case kBlockMsgVehicleAvailable:
        banjoactor_ConsiderSeat(entity, static_cast<BlockMessageVehicleAvailable*>(data));
        break;
    default:
        break;
    }
    actor_HandleMessage(object, data);
}

// 0x82415278
void banjoactor_SendFreezeToParty(Entity* entity)
{
    constexpr int32_t kInterval = 300;
    const MultiplayerObject* const net = entity->netObject;
    if (!net)
        return;
    MultiplayerSession* const party = net->party;
    for (const auto& [key, machine] : party->activeLinks)
    {
        FreezeMessage* const message = FreezeMessage_Create();
        message->targetKey = net->key;
        NetMessage_SetResendInterval(message, kInterval);
        MultiplayerSession_SendMessage(party, message, NetMachine_GetPeer(MultiplayerSession_FindMachineByKey(party, machine->key)));
    }
}

// 0x823CF5F8
void banjoactor_RemoveReachRecords(Entity* entity, const void* object, InlineArray* records, int32_t own)
{
    auto* record = InlineArray_Begin<ActorReachRecord>(*records);
    while (record < InlineArray_End<ActorReachRecord>(*records))
    {
        if (record->entity != object && record->body != object)
        {
            ++record;
            continue;
        }
        if (own && record->body == entity->pickedBody)
        {
            entity->pickedBodyTime = 0.0f;
            entity->pickedBody = nullptr;
        }
        InlineArray_RemoveUnordered(records, record);
    }
}

// 0x823D1270
void banjoactor_SetUpReachAndSights(Entity* entity)
{
    constexpr uint32_t kFilterInfo = 0x1A;
    if (entity->makesReachPhantom && Entity_IsLocalHumanPlayer(entity))
    {
        Vec4 box[2];
        banjoactor_GetReachBox(box, entity, &entity->reachKind);
        entity->reachPhantom = static_cast<HavokAabbPhantom*>(avatars_misc::NewPhantom(box[0], box[1], kFilterInfo));
        HavokWorldObject_SetUserData(entity->reachPhantom, entity);
        hkpWorld_AddPhantom(entity->world->physics.havokWorld, entity->reachPhantom);
        entity->reachCentre[0] = entity->position.x;
        entity->reachCentre[1] = entity->position.y;
        entity->reachCentre[2] = entity->position.z;
    }
    if (g_isOnline && IsLocal(entity) && entity->player)
        PlayerSights_Add(entity);
}

// 0x823D1388
void banjoactor_RemoveAfterDeath(Entity* entity)
{
    int32_t players = 0;
    const GameWorld* const world = entity->world;
    for (const auto* entry = InlineArray_Begin<WorldPlayerActor>(world->playerActorArray);
         entry < InlineArray_End<WorldPlayerActor>(world->playerActorArray); ++entry)
    {
        if (Entity_IsLocalHumanPlayer(entry->actor))
            ++players;
    }
    if (const WorldSlot* const slot = g_currentWorldSlot; players == 1 && slot)
    {
        Level_Unload(reinterpret_cast<uintptr_t>(slot->world), 0);
        Level_Request(static_cast<intptr_t>(slot->requestKey), &slot->world->assetId,
                      static_cast<int32_t>(slot->sceneId), slot->activatesOnLoad, slot->runsInBackground, 0);
    }
    Entity_RemoveWithChildren(entity, 0);
}

// 0x82537CF8
uint16_t WorldLevel_FindStatRow(const WorldLevel* level, int32_t type)
{
    constexpr size_t kRowSize = 192;
    const char* const name = type ? kObjectTags[type - 1] : g_nullObjectTag;
    const char* row = static_cast<const char*>(level->statSheet);
    for (uint16_t index = 1;; ++index, row += kRowSize)
    {
        if (std::strcmp(row, g_nullObjectTag) == 0)
            return 0;
        if (std::strcmp(row, name) == 0)
            return index;
    }
}
