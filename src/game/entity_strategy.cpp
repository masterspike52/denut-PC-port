#include "game/entity_strategy.h"

#include <cstring>

#include "core/block_pool.h"
#include "core/inline_array.h"
#include "core/jobs.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/vector_constants.h"
#include "game/actor_drone.h"
#include "game/anim_events.h"
#include "game/avatar_navigation.h"
#include "game/avatar_queries.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/hud_indicators.h"
#include "game/level_elements.h"
#include "game/level_shapes.h"
#include "game/named_assets.h"
#include "game/object_grid.h"
#include "game/player_stats.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/vehicle_block.h"
#include "game/vehicle_boat.h"
#include "game/vehicle_physics.h"
#include "libraries/path_engine.h"

using namespace entity_strategy;

namespace
{
constexpr uint32_t kSearchOutsideShapes = 0x8000; // in ActorStrategy::searchFlags
constexpr uint32_t kSearchKeepsToShape = 0x20000; // likewise
constexpr uint32_t kEntityTranslucent = 0x20;     // in Entity::drawFlags
constexpr uint8_t kGridTypeTarget = 4;
constexpr float kNever = 9999.9f;                  // flt_82109E9C
constexpr char kActorTagPrefix[] = "objTag_BanjoX_Actor_";
constexpr int32_t kTypeLevelBounds = 345;          // the object 82510C08 takes the box of

constexpr uint32_t kBlockFires = 4;        // in VehicleBlockEntry::flags
constexpr uint32_t kBlockHasWeapon = 0x40; // likewise
constexpr uint32_t kBlockPaired = 0x10000;
constexpr uint32_t kFlagByItself = 2; // in VehicleBlock::flags, keeps a weapon from firing
constexpr uint16_t kSmokeSphereKind = 23;

constexpr int32_t kMsgVehicleBlockWeaponFire = 317;        // objMsgId_Banjo_VehicleBlock_WeaponFire
constexpr int32_t kMsgVehicleBlockWeaponGetAIParams = 318; // objMsgId_Banjo_VehicleBlock_WeaponGetAIParams

struct WorldMessageWeaponFire : WorldMessage // 24 bytes on the Xbox
{
    VehicleBlock* block;      // 0x04
    Entity* vehicle;          // 0x08, its vehicle
    int32_t skipsSelfHitTest; // 0x0C
    int32_t skipsCanFireTest; // 0x10
    int32_t hasFired;         // 0x14
};
struct WorldMessageWeaponAIParams : WorldMessage // 20 bytes
{
    int32_t hasAnswered; // 0x04, set by a block that answers
    int32_t pointsUp;    // 0x08, set for a weapon that points along y
    float range;         // 0x0C, how far it reaches, 0 for any distance
    float angle;         // 0x10, how wide, 0 for any direction
};

// What World_ListTargetsInRadius hands its callback.
struct TargetListQuery
{
    Entity* entity; // 0x00
    int32_t unk04;
    Array* targets;      // 0x08, what it has found
    Vec4 position;       // 0x10, the entity's position
    float radius;        // 0x20, the radius
    uint32_t kinds;      // 0x24, the kinds
    uint32_t flags;      // 0x28, the flags
    int32_t ownSideBits; // 0x2C
    int32_t objectType;  // 0x30, the type
    int32_t limit;       // 0x34, the limit
};

bool HasFlag(const Profile* player, uint32_t byte, uint8_t bit)
{
    return (player->flags->data[byte] & bit) != 0;
}
} // namespace

uint8_t g_lastActionParams[0xB0]; // 0x82E1A914

namespace entity_strategy
{
void SetAlpha(Entity* entity, float alpha)
{
    entity->colour.w = alpha;
    entity->colourWeight = 1.0f;
    if (alpha < 1.0f)
        entity->drawFlags |= kEntityTranslucent;
    else
        entity->drawFlags &= ~kEntityTranslucent;
}

void PushTarget(Array** targets, TargetBox* box, float distance)
{
    auto* const target = static_cast<StrategyTarget*>(Array_Push(targets));
    target->box = box;
    target->distance = distance;
}

void SetOnlyTarget(Array** targets, TargetBox* box)
{
    (*targets)->end = (*targets)->begin;
    PushTarget(targets, box, 0.0f);
}

void RemoveTarget(Array* targets, const void* box)
{
    for (StrategyTarget* it = TargetsBegin(targets); it < TargetsEnd(targets);)
    {
        if (it->box == box)
            Array_RemoveElement(targets, it);
        else
            ++it;
    }
}
} // namespace entity_strategy

// 0x823D3E50
void banjoactorStrategy_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(BanjoActorStrategy);
    sizes->paramsSize = sizeof(BanjoActorStrategyParams);
}

// 0x823D3E68
const ObjectClass* BanjoactorStrategy_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {banjoactorStrategy_GetSize, banjoactorStrategy_Init, ObjectClass_DoNothing, banjoactorStrategy_HandleMessage,
         nullptr},
        banjoactorStrategy_Step,
        ObjectClass_DoNothing,
        banjoactorStrategy_OnEnter,
        actorStrategy_OnLeave};
    return &objectClass;
}

// 0x823D3EF8
int32_t banjoactorStrategy_Init(Object* object, const ObjCreateParams* params)
{
    auto* const strategy = static_cast<BanjoActorStrategy*>(object);
    strategy->threateningVehicle = nullptr;
    strategy->startHealth = static_cast<const BanjoActorStrategyParams*>(params)->startHealth;
    const int32_t tag = strategy->entity->tag;
    const char* const name = tag ? kObjectTags[tag - 1] : g_nullObjectTag;
    if (std::strstr(name, kActorTagPrefix))
    {
        char asset[128];
        String_Printf(asset, sizeof(asset), "actorhitdialog_%s", name + sizeof(kActorTagPrefix) - 1);
        NamedAssets_Find(asset, &strategy->hitDialog);
    }
    return 1;
}

// 0x823D3F90
void banjoactorStrategy_OnEnter(Object* object, int32_t state, int32_t old)
{
    if (state == kActorStrategyExitExclusionRegion)
        ++static_cast<BanjoActorStrategy*>(object)->busyCount;
    else
        actorStrategy_OnEnter(object, state, old);
}

// 0x82510C08. While the first player has flag 0x69F and not 0x6A3, whether the point is in the type 345 object's box.
static bool banjoactorStrategy_IsInLevelBounds(LevelFillers* block, const Vec4& point)
{
    const Profile* const player = g_session.players[0];
    if (!HasFlag(player, 211, 0x80) || HasFlag(player, 212, 8))
        return false;
    GameWorld* const world = block->world;
    WorldLevel* const level = world->level;
    if (!level->boundsFound)
    {
        for (auto* it = InlineArray_Begin<WorldObjectEntry>(world->objects);
             it < InlineArray_End<WorldObjectEntry>(world->objects); ++it)
        {
            if (it->type != kTypeLevelBounds)
                continue;
            avatar_GetWorldAabb(reinterpret_cast<Entity*>(it->object), &level->boundsLow, &level->boundsHigh);
            level->boundsFound = 1;
            level->boundsLow.y -= 2.0f;
            level->boundsHigh.y += 2.0f;
            break;
        }
    }
    return level->boundsFound && Aabb_ContainsPointMinMax(&point.x, &level->boundsLow.x, &level->boundsHigh.x);
}

// 0x823F10A8. Whether the dialog at the front of the level's queue still has it speak or be spoken to.
static bool banjoactorStrategy_IsInQueuedDialog(const Entity* entity)
{
    const WorldLevel* const level = entity->world->level;
    if (!level || !level->dialogQueue)
        return false;
    const auto* const front = reinterpret_cast<Dialog* const*>(RingQueue_Front(level->dialogQueue->queue));
    if (!front || !*front)
        return false;
    const Dialog* const dialog = *front;
    const int32_t index = dialog->lineIndex;
    if (index > -1)
    {
        const auto* const line = static_cast<const DialogLine*>(Array_At(dialog->lines, static_cast<uint32_t>(index)));
        if (line && (line->speaker == entity || line->listener == entity))
            return true;
    }
    if (index < -1)
        return false;
    for (uint32_t i = static_cast<uint32_t>(index + 1); i < Array_Count(dialog->lines); ++i)
    {
        const auto* const line = static_cast<const DialogLine*>(Array_At(dialog->lines, i));
        if (line->kind == 2 && (line->speaker == entity || line->listener == entity))
            return true;
    }
    return false;
}

// 0x822635A8. Whether its navigation agent is where the entity stands, with nothing else in the context there.
static bool banjoactorStrategy_IsNavigationPlaceFree(const Entity* entity, PathEngineContext* context)
{
    constexpr float kMeshUnits = 100.0f;
    NavigationHolder* const holder = entity->navigation ? entity->navigation->holder : nullptr;
    if (!holder || !holder->agent)
        return false;
    const PathEnginePosition at = PathEngineAgent_GetPosition(holder->agent);
    if (at.cell <= -1)
        return false;
    const NavigationSetup* const setup = holder->setup;
    const Vec4 point{entity->position.z * kMeshUnits, entity->position.x * kMeshUnits, entity->position.y * kMeshUnits,
                     entity->position.x * kMeshUnits};
    PathEnginePosition position = NavigationSetup_FindPositionBelow(setup, point);
    if (position.cell <= -1)
    {
        position.x = static_cast<int32_t>(point.x);
        position.y = static_cast<int32_t>(point.y);
        if (NavigationHolder_IsAgentBeyondReach(holder, &position))
            return false;
        return PathEngineMesh_IsImpassableAt(setup->mesh, context, &at) == 0;
    }
    if (NavigationHolder_IsAgentBeyondReach(holder, &position))
        return false;
    return PathEngineMesh_IsImpassableAt(setup->mesh, context, &position) == 0;
}

// 0x8223AC60. Looks at its place on the navigation mesh every one to two seconds; whether it was free last time.
static bool banjoactorStrategy_UpdateIsOnNavigation(Entity* entity)
{
    if (CountDown(&entity->navigationLookDelay, entity->frameTime))
    {
        if (const NavigationSetup* const setup = entity->world->navigation.setup)
        {
            PathEngineContext* const context = entity->navigationPlace == 3   ? setup->contexts[2]
                                              : entity->navigationPlace == 2 ? setup->contexts[1]
                                                                    : setup->contexts[0];
            entity->isOnNavigation = banjoactorStrategy_IsNavigationPlaceFree(entity, context);
        }
        entity->navigationLookDelay = actor_state::Random() + 1.0f;
    }
    return entity->isOnNavigation != 0;
}

// 0x823D41C0. Whether a filler actor may leave: out of the way, and no dialog needs it.
static bool banjoactorStrategy_ShouldFillerLeave(Entity* entity, GameWorld* world)
{
    constexpr float kFarSq = 14400.0f;
    if (entity->leaveDelay > 0.0f)
    {
        entity->leaveDelay = std::max(entity->leaveDelay - entity->frameTime, 0.0f);
        return false;
    }
    Vec4 viewer;
    bool gone = LevelFillers_GetViewerPosition(&world->level->fillers, &viewer) &&
                DistanceSq(entity->position, viewer) >= kFarSq;
    if (!gone)
        gone = banjoactorStrategy_IsInLevelBounds(&world->level->fillers, entity->position) ||
               (!entity->isOnNavigation && !entity->isVisible);
    return gone && !banjoactorStrategy_IsInQueuedDialog(entity);
}

// 0x821F4BC0
void banjoactorStrategy_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                              GameWorld* world)
{
    if (entity->isFiller)
    {
        banjoactorStrategy_UpdateIsOnNavigation(entity);
        if (entity->isLeaving)
        {
            const float alpha = entity->isVisible ? std::max(entity->colour.w - entity->fadeStep, 0.0f) : 0.0f;
            SetAlpha(entity, alpha);
            if (alpha == 0.0f)
                Entity_RemoveWithChildren(entity, 0);
        }
        else if (banjoactorStrategy_ShouldFillerLeave(entity, world))
        {
            entity->isLeaving = 1;
        }
        else if (entity->colour.w < 1.0f)
        {
            SetAlpha(entity, entity->isVisible ? std::min(entity->fadeStep + entity->colour.w, 1.0f) : 1.0f);
        }
    }
    Character_PlayCelebrate(object, mind, body, entity, world);
}

// 0x822318E0
void banjoactorStrategy_HandleMessage(Object* object, void* message)
{
    auto* const strategy = static_cast<BanjoActorStrategy*>(object);
    Entity* const entity = strategy->entity;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
    {
        const GameWorld* const world = static_cast<const WorldMessageWorld*>(message)->world;
        for (int32_t i = 0; i < world->typeSettings.searchRangeCount; ++i)
        {
            if (world->typeSettings.searchRanges[i].objectType == entity->tag)
                strategy->searchRadius = static_cast<float>(world->typeSettings.searchRanges[i].range);
        }
        if (entity->isFiller && world->state == 1)
            SetAlpha(entity, 0.0f);
        break;
    }
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageObject*>(message)->object;
        if (removed == strategy->threateningVehicle)
            strategy->threateningVehicle = nullptr;
        if (removed == entity)
            banjoactorStrategy_RemoveIndicator(strategy);
        break;
    }
    case kObjMsgSceneBegin:
        if (strategy->startHealth > 0.0f)
            actorBody_SetFullHealth(entity->body, strategy->startHealth);
        break;
    case kMsgBanjoActorDespawn:
    {
        auto* const despawn = static_cast<WorldMessageDespawn*>(message);
        if (!entity->isFiller || entity->isLeaving ||
            !LevelElementFillerRegionEntry_ContainsPoint(despawn->element, Vec4{0.0f, 5.0f, 0.0f, 0.0f},
                                  TransformPoint(entity->sphereCentre, entity->transform)))
            break;
        if (despawn->despawnCount >= despawn->limit)
        {
            ++despawn->remainingCount;
        }
        else
        {
            entity->isLeaving = 1;
            ++despawn->despawnCount;
        }
        break;
    }
    case kMsgBanjoActorVehicleProximity:
    {
        auto* const proximity = static_cast<WorldMessageVehicleProximity*>(message);
        if (Entity_IsInWayOf(entity, proximity->vehicle, nullptr))
        {
            strategy->threateningVehicle = proximity->vehicle;
            ++proximity->threatenedCount;
        }
        break;
    }
    default:
        break;
    }
    actorStrategy_HandleMessage(object, message);
}

// 0x821B5EC0
bool Entity_IsInWayOf(const Entity* entity, const Entity* other, float* time)
{
    const float height = Height(entity);
    Vec4 centre = entity->position;
    centre.y += height * 0.5f;
    const Vec4 point = other->position;
    const Vec4 delta{other->velocity.x * 2.0f, other->velocity.y * 2.0f, other->velocity.z * 2.0f, other->velocity.w * 2.0f};
    const float radius = other->modelScale * other->scaleZ * (other->localBoxMax.x - other->localBoxMin.x) * 0.5f +
                         std::max(height * 0.5f, Radius(entity));
    const Vec4 still{};
    float at = 0.0f;
    const bool meets = Math_IntersectRaySphere(&point, &delta, &centre, radius, &still, 1.0f, &at);
    if (time)
        *time = meets ? at * 2.0f : kNever;
    return meets;
}

// 0x823D4038
void banjoactorStrategy_RemoveIndicator(BanjoActorStrategy* strategy)
{
    if (!strategy->hasIndicator)
        return;
    Entity* const entity = strategy->entity;
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (player)
            HudIndicators_Remove(entity->world->level->indicators.levelSet, player,
                                 reinterpret_cast<Object*>(entity), nullptr);
    }
    strategy->hasIndicator = 0;
}

// 0x823D3FB0
void banjoactorStrategy_SetIndicator(BanjoActorStrategy* strategy, int32_t indicator)
{
    banjoactorStrategy_RemoveIndicator(strategy);
    if (!indicator)
        return;
    Entity* const entity = strategy->entity;
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player)
            continue;
        HudIndicators_Add(entity->world, entity->world->level->indicators.levelSet, player,
                          reinterpret_cast<Object*>(entity), nullptr, indicator, 1, 0, nullptr, false);
        strategy->hasIndicator = 1;
    }
}

// 0x822BA768
float avatar_YawDeltaToAvatar(Entity* entity, const Entity* other)
{
    return avatar_YawDeltaToPoint(entity, &other->position);
}

// 0x822BA7F0
float avatar_YawDeltaToTarget(Entity* entity, const TargetBox* box)
{
    return avatar_YawDeltaToPoint(entity, &box->shape.base);
}

// 0x823AC3F0
void Entity_AnswerTalkQuery(Entity* entity, WorldMessagePlayerTalkToQuery* query, int32_t hidesPrompt, int32_t talksInPlace,
                          float talkAngle)
{
    const float delta = std::fabs(avatar_YawDeltaToAvatar(query->asker, entity));
    if (delta > query->maxAngle ||
        (query->answerer && delta > std::fabs(avatar_YawDeltaToAvatar(query->asker, query->answerer))))
        return;
    query->talkAngle = talkAngle;
    query->answerer = entity;
    query->hidesPrompt = hidesPrompt;
    query->talksInPlace = talksInPlace;
}

// 0x82274130
TargetBox* actorStrategy_FindTarget(ActorStrategy* strategy)
{
    if (strategy->findsNoTarget || !strategy->targetKinds)
        return nullptr;
    Entity* const entity = strategy->entity;
    const LevelShape* const shape = entity->targetShape;
    if (shape && (strategy->searchFlags & kSearchKeepsToShape) && !LevelShape_ContainsPoint(&entity->position, shape))
        return nullptr;
    float distance;
    if (!shape || (strategy->searchFlags & kSearchOutsideShapes))
        return TargetSearch_FindNearest(&entity->world->targets, entity, strategy->searchRadius, &distance, strategy->targetKinds,
                                    strategy->searchFlags, entity->targetKind, static_cast<int32_t>(strategy->maxTargetPursuers),
                                    strategy->targetObjectType);
    return TargetSearch_FindNearestInShape(entity, shape, entity->avoidedShape, strategy->searchRadius, &distance, strategy->targetKinds,
                                       strategy->searchFlags, entity->targetKind, static_cast<int32_t>(strategy->maxTargetPursuers),
                                       strategy->targetObjectType);
}

// 0x8239E810, World_ListTargetsInRadius's grid callback
static int32_t World_AddTargetIfMatching(void* entry, void* context)
{
    auto* const query = static_cast<TargetListQuery*>(context);
    auto* const box = static_cast<TargetBox*>(static_cast<ObjectGridEntry*>(entry)->owner);
    if (!TargetSearch_IsCandidate(query->entity, box, query->kinds, query->flags, query->ownSideBits,
                                                       query->unk04, query->limit, query->objectType))
        return 1;
    const float distanceSq = DistanceSq(query->position, box->shape.base);
    const float reach = std::max(box->shape.axis.y, box->shape.radius) + query->radius;
    if (distanceSq > reach * reach ||
        !TargetSearch_PassesReachTests(query->entity, box, query->flags))
        return 1;
    if (!query->targets)
        query->targets = Array_Create(sizeof(StrategyTarget), 4);
    PushTarget(&query->targets, box, std::sqrt(distanceSq));
    return 1;
}

// 0x8239E390
Array* World_ListTargetsInRadius(GameWorld* world, Entity* entity, uint32_t kinds, uint32_t flags, float radius,
                            int32_t unk, int32_t ownSideBits, int32_t limit, int32_t type)
{
    TargetListQuery query{};
    query.entity = entity;
    query.unk04 = unk;
    query.position = entity->position;
    query.radius = radius;
    query.kinds = kinds;
    query.flags = flags;
    query.ownSideBits = ownSideBits;
    query.objectType = type;
    query.limit = limit;
    ObjectGrid* const grid = &world->objectGrid;
    const int32_t slot = ObjectGrid_ClaimQuerySlot(grid);
    ObjectGrid_QueryCube(grid, &query.position, radius, kGridTypeTarget, World_AddTargetIfMatching, slot,
                         &query);
    grid->slotsInUse[slot] = 0;
    return query.targets;
}

// 0x8253BCE8
void StrategyWeapon_Init(StrategyWeapon* weapon, const float* times)
{
    weapon->minFireTime = times[0];
    weapon->maxFireTime = times[1];
    weapon->minWaitTime = times[2];
    weapon->maxWaitTime = times[3];
    weapon->closeRange = times[4];
    weapon->farRange = times[5];
    weapon->fireTimeLeft = RandomBetween(weapon->minFireTime, weapon->maxFireTime);
}

// 0x8253C0F0. The first target within range of the block and the angle about where it points.
static TargetBox* VehicleBlock_FindTargetInAim(const VehicleBlock* block, const Array* targets, float range,
                                                   float angle, int32_t up)
{
    const Vec4 axis = up ? Vec4{0.0f, 1.0f, 0.0f, 0.0f} : Vec4{0.0f, 0.0f, 1.0f, 0.0f};
    const Vec4 direction = Vec3_Normalize(Quat_Rotate(Quat_FromMatrix(block->transform), axis));
    for (const StrategyTarget* it = TargetsBegin(targets); it < TargetsEnd(targets); ++it)
    {
        const Vec4 delta = Sub(BoxMiddle(it->box), block->transform.r[3]);
        if (range != 0.0f && Dot3(delta, delta) > range * range)
            continue;
        if (angle == 0.0f || Dot3(Vec3_Normalize(delta), direction) > 1.0f - angle * 0.5f)
            return it->box;
    }
    return nullptr;
}

// 0x8253BD70
bool StrategyWeapon_FireAtTargets(ActorStrategy* strategy, StrategyWeapon* weapon, const Array* targets)
{
    const Entity* const entity = strategy->entity;
    Entity* const vehicle = entity->ride;
    if (!vehicle)
        return false;
    if (weapon->waitTimeLeft != 0.0f)
    {
        if (CountDown(&weapon->waitTimeLeft, entity->frameTime))
            weapon->fireTimeLeft = RandomBetween(weapon->minFireTime, weapon->maxFireTime);
        return false;
    }
    if (!targets || targets->end == targets->begin)
        return false;

    bool fired = false;
    for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
    {
        if (!(it->flags & kBlockHasWeapon))
            continue;
        WorldMessageWeaponAIParams params{};
        WorldMessage_Init(&params, kMsgVehicleBlockWeaponGetAIParams);
        params.hasAnswered = 0;
        Send(it->block, &params);
        if (!params.hasAnswered || (it->block->flags & kFlagByItself) ||
            !VehicleBlock_FindTargetInAim(it->block, targets, params.range, params.angle, params.pointsUp))
            continue;
        WorldMessageWeaponFire fire{};
        WorldMessage_Init(&fire, kMsgVehicleBlockWeaponFire);
        fire.block = it->block;
        fire.vehicle = vehicle;
        fire.skipsSelfHitTest = 1;
        fire.skipsCanFireTest = 0;
        fire.hasFired = 0;
        Send(it->block, &fire);
        fired = true;
    }
    if (fired && CountDown(&weapon->fireTimeLeft, entity->frameTime))
        weapon->waitTimeLeft = RandomBetween(weapon->minWaitTime, weapon->maxWaitTime);

    float nearest = weapon->farRange + 1.0f;
    for (const StrategyTarget* it = TargetsBegin(targets); it < TargetsEnd(targets); ++it)
    {
        const float distance = Distance(BoxMiddle(it->box), vehicle->position);
        if (distance >= nearest)
            continue;
        nearest = distance;
        if (distance < weapon->closeRange)
            break;
    }
    if (weapon->runsCloseBlocks)
    {
        if (nearest > weapon->farRange)
        {
            Vehicle_StopBlocks(vehicle, kSmokeSphereKind);
            weapon->runsCloseBlocks = 0;
        }
    }
    else if (nearest < weapon->closeRange)
    {
        for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
        {
            if ((it->flags & kBlockFires) && it->block->kind == kSmokeSphereKind)
                vehicleBlock_FireEntry(it->block, vehicle, 0);
        }
        weapon->runsCloseBlocks = 1;
    }
    return fired;
}

// 0x8253BC60
void Vehicle_SetUpForStrategy(Entity* vehicle, int32_t on)
{
    EntityAvatarVehicleState& parts = vehicle->vehicleParts;
    for (uint32_t i = 0; i < parts.carCount; ++i)
    {
        VehicleCar* const car = parts.cars[i];
        car->leastFriction = 0.8f;
        car->leastViscosity = 0.4f;
        car->hasLeastFriction = 1;
        car->steering->steersDirectly = 1;
    }
    if (vehicle->controllers[2])
        static_cast<VehicleBoat*>(vehicle->controllers[2])->alignMinSpeed = 1.0f;
    vehicle->hasUnlimitedAmmo = 1;
    vehicle->hasUnlimitedFuel = 1;
    vehicle->neverRecovers = on != 0;
}

// 0x8253BB78
void Vehicle_UpdateStrategyGrip(Entity* vehicle)
{
    const int32_t clear = !(vehicle->vehicleState & 0x20) && !(vehicle->vehicleFlags & 0x200) && !(vehicle->vehicleFlags & 2) &&
                          !LevelPushers_HasBodyInside(vehicle->world->level, vehicle->rigidBody);
    EntityAvatarVehicleState& parts = vehicle->vehicleParts;
    for (uint32_t i = 0; i < parts.carCount; ++i)
    {
        VehicleCar* const car = parts.cars[i];
        car->leastFriction = 0.8f;
        car->leastViscosity = 0.4f;
        car->hasLeastFriction = clear;
        car->steering->steersDirectly = 1;
    }
    if (vehicle->controllers[2])
        static_cast<VehicleBoat*>(vehicle->controllers[2])->alignMinSpeed = 1.0f;
}

// 0x823D1118
void Entity_RecordPastPosition(Entity* entity, const Vec4& position, const float* angles)
{
    if (entity->hasPastPositions)
    {
        for (int i = 2; i > 0; --i)
        {
            entity->pastPositions[i] = entity->pastPositions[i - 1];
            std::memcpy(entity->pastAngles[i], entity->pastAngles[i - 1], sizeof(entity->pastAngles[i]));
        }
    }
    else
    {
        for (int i = 1; i < 3; ++i)
        {
            entity->pastPositions[i] = position;
            std::memcpy(entity->pastAngles[i], angles, sizeof(entity->pastAngles[i]));
        }
        entity->hasPastPositions = 1;
    }
    entity->pastPositions[0] = position;
    std::memcpy(entity->pastAngles[0], angles, sizeof(entity->pastAngles[0]));
}

// 0x821F4728
bool actorStrategy_UpdatePlayerNear(ActorStrategy* strategy, float distance)
{
    constexpr float kDefaultDistance = 100.0f;
    Entity* const entity = strategy->entity;
    const Entity* const player = World_GetLocalPlayerActor(entity->world);
    if (distance < 0.0f)
        distance = kDefaultDistance;
    entity->isPlayerNear = player && DistanceSq(entity->position, player->position) <= distance * distance;
    return entity->isPlayerNear != 0;
}

namespace
{
struct SendWithinRadius // what World_SendMessageInRadius hands its callback
{
    void* message;  // 0x00, the message
    Vec4 point;     // 0x10, the point
    float radiusSq; // 0x20, the radius squared
};
} // namespace

// 0x823951D8, World_SendMessageInRadius's grid callback
static int32_t Avatar_SendMessageIfWithinRadius(void* entry, void* context)
{
    const auto* const query = static_cast<const SendWithinRadius*>(context);
    auto* const entity = static_cast<Entity*>(static_cast<ObjectGridEntry*>(entry)->owner);
    if (DistanceSq(entity->position, query->point) < query->radiusSq)
        Send(entity, query->message);
    return 1;
}

// 0x82395158
void World_SendMessageInRadius(GameWorld* world, float radius, void* message, const Vec4* point, int32_t type)
{
    SendWithinRadius query{message, *point, radius * radius};
    ObjectGrid* const grid = &world->objectGrid;
    const int32_t slot = ObjectGrid_ClaimQuerySlot(grid);
    ObjectGrid_QueryCube(grid, point, radius, type, Avatar_SendMessageIfWithinRadius, slot, &query);
    grid->slotsInUse[slot] = 0;
}

// 0x8220D470
void Entity_SetNavigationObstacle(Entity* entity, int32_t on)
{
    const Navigation* const navigation = entity->navigation;
    if (!navigation || !navigation->holder || !navigation->holder->agent)
        return;
    PathEngineAgent* const agent = navigation->holder->agent;
    PathEngineObstacleSet* const set = navigation->holder->obstacleSet;
    const bool holds = set && PathEngineObstacleSet_HasAgent(set, agent);
    if (on && set && !holds)
        PathEngineObstacleSet_AddAgent(set, agent);
    else if (!on && holds)
        PathEngineObstacleSet_RemoveAgent(set, agent);
}

// 0x825D8BF0
void Vehicle_TapBlocks(Entity* vehicle, int32_t kind)
{
    for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
    {
        if (!(it->flags & kBlockFires) || static_cast<int16_t>(it->block->kind) != kind)
            continue;
        vehicleBlock_FireEntry(it->block, vehicle, 0);
        for (uint32_t i = 0; i < it->block->buttonEntryCount; ++i)
            vehicleBlock_StopFireEntry(it->block, vehicle, static_cast<int32_t>(i));
    }
}

// 0x825D8C80
void Vehicle_StopBlocks(Entity* vehicle, int32_t kind)
{
    for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
    {
        if (!(it->flags & kBlockFires) || static_cast<int16_t>(it->block->kind) != kind)
            continue;
        for (uint32_t i = 0; i < it->block->buttonEntryCount; ++i)
            vehicleBlock_StopFireEntry(it->block, vehicle, static_cast<int32_t>(i));
    }
}

// 0x825D8D00
void Vehicle_SwitchPairedBlocks(Entity* vehicle, int32_t kind, int32_t on)
{
    for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
    {
        if (!(it->flags & kBlockPaired) || static_cast<int16_t>(it->block->kind) != kind)
            continue;
        int32_t pair[16] = {on, 0};
        reinterpret_cast<VehicleBlockClass*>(it->block)->TakeNetPair(vehicle, pair);
    }
}

// 0x825E9890
void Vehicle_SetSpecospyParams(Entity* vehicle, const void* params)
{
    if (vehicle->specospyParams)
        Mem_Free(vehicle->specospyParams);
    vehicle->specospyParams = Mem_Alloc(sizeof(g_lastActionParams));
    std::memcpy(vehicle->specospyParams, params, sizeof(g_lastActionParams));
    std::memcpy(g_lastActionParams, params, sizeof(g_lastActionParams));
    vehicle->hasSpecospyParams = 1;
    vehicle->areSpecospyParamsNew = 1;
}
