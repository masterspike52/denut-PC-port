#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/caff.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "game/avatars_showdown_town.h"
#include "game/entity_math.h"
#include "game/entity_mind_common.h"
#include "game/entity_mind_navigation.h"
#include "game/entity_states.h"
#include "game/entity_strategy_townsfolk_common.h"
#include "game/level_elements.h"
#include "game/level_shapes.h"
#include "game/object_grid.h"
#include "game/random_points.h"
#include "game/script_conditions.h"

using namespace entity_strategy;

// How the townsfolk pick the spots they go to, meet at and leave.
namespace
{
constexpr int32_t kEntityGridType = 1;

// What the grid query for a spot goes by, and what it finds.
struct SpotSearch
{
    TownsfolkSpot* const* excludedSpots; // 0x00, the spots it leaves out
    int32_t excludedCount;               // 0x04, how many
    uint32_t kind;                       // 0x08, a kind
    int32_t excludesKind;                // 0x0C, set, it takes any kind but that, else only that
    int32_t needsRoom;                   // 0x10, set, only a spot with room
    GameWorld* world;                    // 0x14
    const Element47Entry* region;        // 0x18, only spots in it, or null
    InlineArray found;                   // 0x1C, the TownsfolkSpot pointers found
};

// The physics part of the world's avatar the spot is on, or null.
Entity_758* SpotPart(const GameWorld* world, const TownsfolkSpot* spot)
{
    const auto* const avatar = static_cast<const Entity*>(world->background);
    const void* const attachment = spot->follow;
    for (Entity_758* part = avatar->movingParts; part < avatar->movingPartsEnd; ++part)
    {
        if (part->attachment == attachment)
            return part;
    }
    return nullptr;
}

bool IsStill(const Vec4& velocity)
{
    constexpr float kStill = 0.001f;
    return std::fabs(velocity.x) <= kStill && std::fabs(velocity.y) <= kStill && std::fabs(velocity.z) <= kStill;
}

void TakeRoom(TownsfolkSpot* spot)
{
    if (static_cast<int32_t>(spot->occupantCount) < static_cast<int32_t>(spot->capacity))
        ++spot->occupantCount;
}
} // namespace

// 0x825150D0
bool entityStrategyTownsfolk_util_825150D0(GameWorld* world, const TownsfolkSpot* spot)
{
    constexpr float kMostTilt = 0.087f; // 5 degrees
    if (!spot->locator || !spot->follow)
        return true;
    float angles[3];
    EntityAvatarShowDownTownCraneSmall_util_82317590(angles, spot->locator);
    if (std::fabs(angles[0]) > kMostTilt || std::fabs(angles[2]) > kMostTilt)
        return false;
    const Entity_758* const part = SpotPart(world, spot);
    return !part ||
           (IsStill(HavokRigidBody_LinearVelocity(part->body)) && IsStill(HavokRigidBody_AngularVelocity(part->body)));
}

// 0x82514C80
void entityStrategyTownsfolk_Slot7_helper(TownsfolkSpots* spots, TownsfolkSpot* spot, Entity* entity)
{
    if (!spot->locator || !spot->follow)
        return;
    *static_cast<TownsfolkSpotMotion*>(InlineArray_Push(&spots->queuedMotions)) =
        TownsfolkSpotMotion{1, spot};
    const Entity_758* const part = SpotPart(spots->world, spot);
    if (!part)
        return;
    Entity_758_D4* const body =
        part->body && HavokEntity_World(part->body) ? part->body : part->spareBody;
    if (body)
        entity->rejectedBody = Caff_Address(body);
}

// 0x82515218
static int32_t UsesStr_actorBodyFlagId_IsStanding_callback(void* entry, void* context)
{
    auto* const spot = static_cast<TownsfolkSpot*>(static_cast<const ObjectGridEntry*>(entry)->owner);
    auto* const search = static_cast<SpotSearch*>(context);
    constexpr uint32_t kAnyKind = 5;
    if (!entityStrategyTownsfolk_util_825150D0(search->world, spot))
        return 1;
    if (search->excludesKind ? spot->kind == search->kind : search->kind != kAnyKind && spot->kind != search->kind)
        return 1;
    if (search->needsRoom && static_cast<int32_t>(spot->occupantCount) >= static_cast<int32_t>(spot->capacity))
        return 1;
    if (const Element47Entry* const region = search->region)
    {
        const float margin = region->roamMargin;
        if (!Common_util_82510D08(region, Vec4{margin, margin, margin, margin}, spot->position))
            return 1;
    }
    if (search->excludedSpots && std::find(search->excludedSpots, search->excludedSpots + search->excludedCount, spot) != search->excludedSpots + search->excludedCount)
        return 1;
    *static_cast<TownsfolkSpot**>(InlineArray_Push(&search->found)) = spot;
    return 1;
}

// 0x82235988. A random one of the spots, likelier the nearer its way is to forward; least is the lowest weight.
static TownsfolkSpot* UsesStr_actorBodyFlagId_IsStanding_helper_82235988(const InlineArray* found, const Vec4& position,
                                                                         const Vec4& forward, float least)
{
    if (!found->count)
        return nullptr;
    TownsfolkSpot** const spots = InlineArray_Begin<TownsfolkSpot*>(*found);
    const float range = 1.0f - least;
    if (range <= 0.0f)
        return spots[static_cast<int32_t>(actor_state::Random() * static_cast<float>(found->count))];
    float sum = 0.0f;
    for (int32_t i = 0; i < found->count; ++i)
    {
        const Vec4 way = Sub(spots[i]->position, position);
        const float length = std::sqrt(Dot3(way, way));
        const float along = length == 0.0f ? 0.0f : Dot3(forward, way) / length;
        spots[i]->pickWeight = std::max(along, 0.0f) * range + least;
        sum += spots[i]->pickWeight;
    }
    const float pick = actor_state::Random() * sum;
    float reached = 0.0f;
    for (int32_t i = 0; i < found->count; ++i)
    {
        reached += spots[i]->pickWeight;
        if (reached >= pick)
            return spots[i];
    }
    return spots[found->count - 1];
}

// 0x82514E60. A random spot in the box for someone at the position; anyOther set, not one of kind 0, else only those.
static TownsfolkSpot* UsesStr_actorBodyFlagId_IsStanding_helper_82514E60(
    TownsfolkSpots* spots, float least, TownsfolkSpot* const* recent, int32_t anyOther, int32_t withRoom,
    const Element47Entry* region, const Vec4& min, const Vec4& max, const Vec4& position, const Vec4& forward)
{
    constexpr uint32_t kSpotTypes = 0x200;
    constexpr uint32_t kFirstRoom = 5;
    ObjectGrid* const grid = &spots->world->objectGrid;
    SpotSearch search{recent, kTownsfolkRecent, 0, anyOther, withRoom, spots->world, region, {}};
    InlineArray_Init(&search.found, sizeof(TownsfolkSpot*), kFirstRoom, 0);
    const int32_t slot = Common_util_82230050(grid);
    int32_t minCode;
    int32_t maxCode;
    ObjectGrid_AabbToCellRange(&grid->range, &min, &max, &minCode, &maxCode);
    ObjectGrid_QueryAabb(grid, &min, &max, &minCode, &maxCode, kSpotTypes, UsesStr_actorBodyFlagId_IsStanding_callback,
                         slot, &search);
    grid->slotsInUse[slot] = 0;
    TownsfolkSpot* const spot =
        UsesStr_actorBodyFlagId_IsStanding_helper_82235988(&search.found, position, forward, least);
    InlineArray_Free(&search.found);
    return spot;
}

// 0x82514B88. Makes a meeting spot there for so many.
static TownsfolkSpot* UsesStr_actorBodyFlagId_IsStanding_helper_82514B88(TownsfolkSpots* spots, int32_t most,
                                                                         const Vec4& position, const Vec4& facing)
{
    constexpr float kSize = 10.0f;
    constexpr uint32_t kSpotTypes = 0x200;
    auto* const spot = static_cast<TownsfolkSpot*>(Mem_Alloc(sizeof(TownsfolkSpot)));
    *spot = TownsfolkSpot{};
    spot->kind = kSpotMeeting;
    spot->position = position;
    spot->facing = facing;
    spot->width = kSize;
    spot->depth = kSize;
    spot->unk68 = 1;
    spot->capacity = static_cast<uint32_t>(most);
    spot->isMade = 1;
    avatar_util_82395EC8(&spot->gridEntry, spot);
    spot->gridEntry.typeBits |= kSpotTypes;
    WorldHook4_util_821EC0A0(spots, spot);
    *static_cast<TownsfolkSpot**>(InlineArray_Push(&spots->madeSpots)) = spot;
    return spot;
}

// 0x82496F18. The box ahead of the entity it looks for spots in.
static void UsesStr_actorBodyFlagId_IsStanding_helper_82496F18(const TownsfolkStrategy* self, const Entity* entity,
                                                               Vec4* min, Vec4* max, int32_t wide)
{
    const float radius = wide ? self->firstKindSearchRadius : self->spotSearchRadius;
    const Vec4 half{radius, self->spotSearchHeight * 0.5f, radius, 0.0f};
    const Vec4 centre = AddScaled(entity->position, entity_mind::Forward(entity), self->spotSearchForward);
    *min = Sub(centre, half);
    *max = AddScaled(centre, half, 1.0f);
}

// 0x82496688. A free place along the side of the spot.
static int32_t entityStrategyTownsfolk_util_helper(TownsfolkStrategy* self, Entity* entity, const TownsfolkSpot* spot,
                                                   GameWorld* world)
{
    constexpr float kQuarterTurn = 1.5707964f;
    const float half = spot->width * 0.5f;
    const float along = RandomBetween(-half, half);
    const Vec4 point = AddScaled(spot->position, WorldHook7_util(spot->facing, kQuarterTurn), along);
    return entityMindHuman_util_823A6678(entity, nullptr, &point, MindNavigation_Context(world->navigation.setup, entity),
                                         -1.0f, -1.0f, 0.0f, nullptr, 0, 0, 1, &self->spotPlace);
}

// 0x824967C8
int32_t entityStrategyTownsfolk_util_824967C8(TownsfolkStrategy* self, Entity* entity, TownsfolkSpot* spot,
                                              GameWorld* world, const Entity* by)
{
    constexpr float kRoom = 6.0f;
    constexpr float kApart = 0.001f;
    PathEngineContext* const context = MindNavigation_Context(world->navigation.setup, entity);
    Vec4 point = SpotPoint(spot);
    Vec4 middle;
    int32_t found;
    if (spot->occupantCount)
    {
        middle = spot->center;
        Random_PointInDisc(&point, &middle, self->meetingRadius);
        found = entityMindHuman_util_823A6678(entity, nullptr, &point, context, kRoom, kRoom, 0.0f, nullptr, 0, 0, 1,
                                              &self->spotPlace);
    }
    else
    {
        found = entityMindHuman_util_823A6218(entity, &point, &spot->halfDepth, &spot->halfWidth, context, &self->spotPlace, 0);
        middle = self->spotPlace;
        middle.y = point.y;
        const Vec4 way = Sub(point, middle);
        // As on the Xbox, a place right on the point leaves the middle near the world's origin.
        if (std::fabs(way.x) <= kApart && std::fabs(way.y) <= kApart && std::fabs(way.z) <= kApart)
            middle = way;
        else
            middle = AddScaled(middle, way, self->meetingDistance / std::sqrt(Dot3(way, way)));
        spot->center = middle;
    }
    if (!found)
        return 0;
    TakeRoom(spot);
    if (spot->occupantCount == 1)
    {
        WorldMessageTownsfolkAttract message{};
        WorldMessage_Init(&message, kMsgTownsfolkAttract);
        message.partner = by;
        message.spot = spot;
        Common_util_82395158(world, self->attractRange, &message, &middle, kEntityGridType);
    }
    return found;
}

// 0x824964C0. Takes a place at its spot, by the spot's kind; whether there is one.
static int32_t entityStrategyTownsfolk_util(TownsfolkStrategy* self, Entity* entity, GameWorld* world)
{
    constexpr int32_t kState112 = 112; // the actorBodyStateId_ it needs to use the spot
    TownsfolkSpot* const spot = self->spot;
    const Vec4 point = SpotPoint(spot);
    PathEngineContext* const context = MindNavigation_Context(world->navigation.setup, entity);
    int32_t found = 0;
    switch (spot->kind)
    {
    case 0:
    case 4:
        found = entityMindHuman_util_823A6218(entity, &point, &spot->halfDepth, &spot->halfWidth, context, &self->spotPlace, 0);
        break;
    case kSpotMeeting:
        return entityStrategyTownsfolk_util_824967C8(self, entity, spot, world, nullptr);
    case 2:
        if (entity->body->states.states && Common_util_821C5540(&entity->body->states, kState112))
        {
            found = entityMindHuman_util_823A6678(entity, nullptr, &point, context, -1.0f, -1.0f, 0.0f, nullptr, 0, 0,
                                                  1, &self->spotPlace);
        }
        break;
    case 3:
        found = entityStrategyTownsfolk_util_helper(self, entity, spot, world);
        break;
    default:
        break;
    }
    if (found)
        TakeRoom(spot);
    return found;
}

// 0x82496060
int32_t UsesStr_actorBodyFlagId_IsStanding_helper(TownsfolkStrategy* self, Entity* entity, int32_t anyOther,
                                                  int32_t keepSpot)
{
    if (!HasAgent(entity))
        return 0;
    GameWorld* const world = entity->world;
    TownsfolkSpot* const old = self->spot;
    Vec4 min;
    Vec4 max;
    UsesStr_actorBodyFlagId_IsStanding_helper_82496F18(self, entity, &min, &max, !anyOther);
    self->spot = UsesStr_actorBodyFlagId_IsStanding_helper_82514E60(
        &world->level->townsfolkSpots, self->minSpotWeight, self->recentSpots, anyOther, anyOther || !self->goesToFullSpots, self->region, min, max,
        entity->position, entity_mind::Forward(entity));
    if (!self->spot)
        return 0;
    const int32_t found = entityStrategyTownsfolk_util(self, entity, world);
    if (!found)
        self->spot = keepSpot ? old : nullptr;
    else if (keepSpot)
        entityStrategyTownsfolk_util_82496E38(self, old, entity, 0);
    return found;
}

// 0x82496228
int32_t UsesStr_actorBodyFlagId_IsStanding_helper_82496228(TownsfolkStrategy* self, Entity* entity, const Entity* other)
{
    constexpr float kLift = 1.0f;
    const Vec4 facing{1.0f, 0.0f, 0.0f, 0.0f};
    GameWorld* const world = entity->world;
    TownsfolkSpots* const spots = &world->level->townsfolkSpots;
    const Vec4 halfWay = AddScaled(Vec4{}, Sub(other->position, entity->position), 0.5f);
    Vec4 middle = AddScaled(entity->position, halfWay, 1.0f);
    if (!entityMindHuman_util_823A6080(entity, &middle, MindNavigation_Context(world->navigation.setup, entity), &middle,
                                       std::sqrt(Dot3(halfWay, halfWay)), 0))
    {
        return 0;
    }
    middle.y = entity->position.y + kLift;
    TownsfolkSpot* const made =
        UsesStr_actorBodyFlagId_IsStanding_helper_82514B88(spots, self->meetingCapacity, middle, facing);
    TownsfolkSpot* const old = self->spot;
    self->spot = made;
    const int32_t found = entityStrategyTownsfolk_util_824967C8(self, entity, made, world, other);
    if (found)
    {
        entityStrategyTownsfolk_util_82496E38(self, old, entity, 0);
        return found;
    }
    if (made->isMade && made->kind == kSpotMeeting && static_cast<int32_t>(made->occupantCount) <= 0)
    {
        TownsfolkSpot** const end = InlineArray_End<TownsfolkSpot*>(spots->madeSpots);
        TownsfolkSpot** const it = std::find(InlineArray_Begin<TownsfolkSpot*>(spots->madeSpots), end, made);
        if (it != end)
        {
            Mem_Free(made);
            *it = nullptr;
            InlineArray_Remove_822ED9F0(&spots->madeSpots, it);
        }
    }
    self->spot = old;
    return 0;
}

// 0x824963F8
int32_t entityStrategyTownsfolk_HandleMessage_helper_824963F8(TownsfolkStrategy* self, Entity* entity,
                                                              TownsfolkSpot* spot)
{
    if (!HasAgent(entity) || static_cast<int32_t>(spot->occupantCount) >= static_cast<int32_t>(spot->capacity))
        return 0;
    TownsfolkSpot* const old = self->spot;
    self->spot = spot;
    const int32_t found = entityStrategyTownsfolk_util(self, entity, entity->world);
    if (!found)
    {
        self->spot = old;
    }
    else if (old)
    {
        if (static_cast<int32_t>(old->occupantCount) > 0)
            --old->occupantCount;
        if (old->talker == entity)
            old->talker = nullptr;
    }
    return found;
}

// 0x82496E38
void entityStrategyTownsfolk_util_82496E38(TownsfolkStrategy* self, TownsfolkSpot* spot, Entity* entity,
                                           int32_t remember)
{
    if (spot)
    {
        if (spot->talker == entity)
            spot->talker = nullptr;
        if (static_cast<int32_t>(spot->occupantCount) > 0)
            --spot->occupantCount;
        if (remember && (!spot->isMade || spot->kind != kSpotMeeting))
        {
            self->recentSpots[self->nextRecentSpot] = spot;
            if (++self->nextRecentSpot >= kTownsfolkRecent)
                self->nextRecentSpot = 0;
        }
        if (self->spot == spot)
        {
            self->spot = nullptr;
            self->isAtSpot = 0;
        }
    }
    ActorSyncEntry* const sync = entity->syncEntry;
    entity->syncKey = 0;
    if (sync)
        actorMind_util_82383F40(sync);
    entity->syncEntry = nullptr;
}
