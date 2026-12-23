#include "game/actor_body_reach.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "core/inline_array.h"
#include "game/avatar_callouts.h"
#include "game/avatar_step.h"
#include "game/camera.h"
#include "game/challenges.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/multiplayer.h"
#include "game/object_grid.h"
#include "game/player_camera.h"
#include "game/profiles.h"
#include "game/state_common.h"
#include "game/ui.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"
#include "libraries/havok.h"

using namespace actor_state;

namespace
{
constexpr float kTwoPi = 6.2831855f;
constexpr float kRideRange = 50.0f;
constexpr float kHoldRange = 15.0f;
constexpr float kRange = 8.0f;
constexpr float kPhantomMargin = 2.0f;
constexpr float kMovedSq = 4.0f; // how far, squared, before the phantom follows
constexpr float kPickedTime = 0.4f;
constexpr float kCycledTime = 5.0f;
constexpr int32_t kCalloutNextTarget = 70;
constexpr int32_t kNetConnected = 5; // MultiplayerSession::state

constexpr uint32_t kPropertyVehicle = 0x2009;
constexpr uint32_t kProperty200B = 0x200B;
constexpr uint32_t kPropertyNoReach = 0x2019;
constexpr uint32_t kPropertyId = 0x201B;
constexpr uint32_t kProperty2022 = 0x2022;
constexpr uint32_t kProperty2024 = 0x2024;
constexpr uint32_t kProperty2025 = 0x2025;

// Entity::bodyFlags.
constexpr uint32_t kEntityAttachable = 0x10;
constexpr uint32_t kEntityReachWhenFixed = 0x100;

// Entity::vehicleFlags, a vehicle's.
constexpr uint32_t kVehicleNoEdit = 0x400;
constexpr uint32_t kVehicle2000 = 0x2000;

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}
Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}
Vec4 Scale(const Vec4& v, float s)
{
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}
Vec4 Splat(float s)
{
    return Vec4{s, s, s, s};
}

float ReachRange(const Entity* entity)
{
    if (entity->ride)
        return kRideRange;
    return entity->carriedBody ? kHoldRange : kRange;
}

int Compare(float a, float b)
{
    return a < b ? -1 : a > b;
}

// Whether the online game lets the player use the entity.
bool OnTeam(const Entity* other, const Profile* player)
{
    if (!other->usableOnline)
        return false;
    if (!other->ownerOnlyOnline || Common_util_8226D180() || !other->onlineOwner)
        return true;
    return Multiplayer_IsTeamGame() ? other->onlineOwner->team == player->team : other->onlineOwner == player;
}

bool InPlayersView(const Entity* entity, const Vec4& centre, float radius)
{
    const uint32_t slot = Player_SlotFromController(entity->player);
    return g_viewportCameras[slot] && Frustum_SphereVisible(&g_viewportFrustums[slot], &centre, radius);
}

// The index of the body's record, or -1.
int32_t FindRecord(const InlineArray& records, const void* body)
{
    const auto* const begin = InlineArray_Begin<const ActorReachRecord>(records);
    for (int32_t i = 0; i < records.count; ++i)
    {
        if (begin[i].body == body)
            return i;
    }
    return -1;
}

void Clear(InlineArray* array)
{
    array->count = 0;
    array->end = array->data;
}

void SortRecords(InlineArray* records, int (*compare)(const void*, const void*))
{
    if (records->end > records->data)
        std::qsort(records->data, records->count, records->elementSize, compare);
}
} // namespace

// 0x823CF190
int banjoactorBody_Slot9_callback(const void* a, const void* b)
{
    return Compare(static_cast<const ActorReachRecord*>(a)->angleFromBest, static_cast<const ActorReachRecord*>(b)->angleFromBest);
}

// 0x823CF1C0
int banjoactorBody_Slot9_callback_823CF1C0(const void* a, const void* b)
{
    const auto* const first = static_cast<const ActorReachRecord*>(a);
    const auto* const second = static_cast<const ActorReachRecord*>(b);
    if (((first->flags ^ second->flags) & kActorReachHeld) && first->vehicleBlockCount == second->vehicleBlockCount)
        return (first->flags & kActorReachHeld) ? 1 : -1;
    return Compare(first->angleFromBest, second->angleFromBest);
}

// 0x823CF228
int banjoactorBody_Slot9_callback_823CF228(const void* a, const void* b)
{
    return Compare(static_cast<const ActorReachRecord*>(a)->turnToIt, static_cast<const ActorReachRecord*>(b)->turnToIt);
}

// 0x823CF258
float banjoactorBody_Slot9_helper_823CF258(const ActorReachRecord* record, int32_t vehicles, int32_t holding,
                                           int32_t heldId, float range)
{
    float score = vehicles && !g_isOnline ? static_cast<float>(record->vehicleBlockCount) * 10.0f : 0.0f;
    score += Math_Remap(record->heightAbove, -range, range, 0.0f, 1.0f);
    score += 1.5f / (record->groundDistance + 1.0f);
    score += 1.0f - std::fabs(record->turnToIt) * 0.31830987f;

    bool fits = false;
    if (!vehicles && !holding)
    {
        if (record->flags & kActorReach2000)
            score *= 1.2f;
    }
    else if (!vehicles)
    {
        if (record->flags & kActorReachFixed)
        {
            if (heldId == -1 || record->bodyId == heldId)
            {
                score *= 4.0f;
                fits = true;
            }
        }
        else if (record->blockAnswer && std::fabs(record->turnToIt) < kHalfPi)
        {
            score *= 2.5f;
            fits = true;
        }
    }
    if (record->flags & kActorReachLocalAvatar)
        score *= 0.8f;
    if (record->flags & kActorReach800)
        score *= 0.8f;
    if (!vehicles && ((holding && !fits) || !(record->flags & kActorReachInView)))
        return 0.0f;
    return score;
}

// 0x823CF3D8
void banjoactorBody_util_823CF3D8(Vec4* out, Entity* entity, int32_t* kind)
{
    if (kind)
        *kind = entity->ride ? 2 : entity->carriedBody ? 1 : 0;
    Vec4 low = entity->position;
    Vec4 high = entity->position;
    if (entity->ride)
        Common_util_82216F80(entity->ride->rigidBody, &low, &high);
    const Vec4 margin = Splat(ReachRange(entity) + kPhantomMargin);
    out[0] = Sub(low, margin);
    out[1] = Add(high, margin);
}

// 0x823CF4E0
void banjoactorBody_Slot9_helper_823CF4E0(InlineArray* records, int32_t vehicles, int32_t holding, int32_t heldId,
                                          float range)
{
    auto* const begin = InlineArray_Begin<ActorReachRecord>(*records);
    auto* const end = InlineArray_End<ActorReachRecord>(*records);
    const ActorReachRecord* best = begin;
    float bestScore = banjoactorBody_Slot9_helper_823CF258(begin, vehicles, holding, heldId, range);
    for (const ActorReachRecord* record = begin + 1; record < end; ++record)
    {
        const float score = banjoactorBody_Slot9_helper_823CF258(record, vehicles, holding, heldId, range);
        if (score > bestScore)
        {
            bestScore = score;
            best = record;
        }
    }
    const float bestAngle = best->turnToIt;
    for (ActorReachRecord* record = begin; record < end; ++record)
    {
        const float turns = WrapAngle(record->turnToIt - bestAngle) * 0.15915494f;
        record->angleFromBest = (turns - std::nearbyint(turns - 0.49999999f)) * kTwoPi;
    }
    SortRecords(records, vehicles ? banjoactorBody_Slot9_callback_823CF1C0 : banjoactorBody_Slot9_callback);
}

// 0x823CEEA8
bool banjoactor_util_823CEEA8(Entity* entity, ActorReachRecord* out)
{
    const auto* const records = InlineArray_Begin<const ActorReachRecord>(entity->reachableBodies);
    if (entity->pickedBody)
    {
        const int32_t index = FindRecord(entity->reachableBodies, entity->pickedBody);
        if (index >= 0)
        {
            *out = records[index];
            return true;
        }
        entity->pickedBody = nullptr;
        entity->pickedBodyTime = 0.0f;
    }
    const bool shared = g_isOnline && UIManager_Get()->isInLobby;
    const bool freeOnly = !entity->carriedBody && !shared;
    for (int32_t i = 0; i < entity->reachableBodies.count; ++i)
    {
        const ActorReachRecord& record = records[i];
        if ((freeOnly && !(record.flags & kActorReachFree)) || (!shared && (record.flags & kActorReachHidden)))
            continue;
        if (!entity->pickedBody)
        {
            entity->pickedBody = record.body;
            entity->pickedBodyTime = kPickedTime;
        }
        *out = record;
        return true;
    }
    *out = {};
    return false;
}

// 0x82274000
int32_t banjoactor_util_82274000(void* body)
{
    if (!body || !HavokEntity_HasProperty(body, kPropertyId))
        return -1;
    return static_cast<int32_t>(HavokEntity_PropertyValue(body, kPropertyId));
}

// 0x823CF6A0
void banjoactorBody_Slot9_helper_823CF6A0(Entity* entity)
{
    if (!entity->pickStep)
        return;
    InlineArray* const array = &entity->reachableBodies;
    const auto* const records = InlineArray_Begin<const ActorReachRecord>(*array);
    if (!entity->pickedBody && array->end != array->data)
        entity->pickedBody = records->body;
    SortRecords(array, banjoactorBody_Slot9_callback_823CF228);
    ActorReachRecord picked;
    if (banjoactor_util_823CEEA8(entity, &picked))
    {
        const int32_t start = FindRecord(*array, picked.body);
        int32_t index = start;
        uint32_t flags;
        do
        {
            const int32_t next = index + entity->pickStep;
            index = next < 0 ? array->count - 1 : next < array->count ? next : 0;
            flags = records[index].flags;
        } while ((!(flags & kActorReachInView) || !(flags & (kActorReachFree | kActorReachFixed))) && index != start);
        entity->pickedBody = records[index].body;
        entity->pickedBodyTime = kCycledTime;
        if (index != start)
            Common_util_82223698(entity, kCalloutNextTarget, nullptr);
    }
    entity->pickStep = 0;
}

// 0x82205CC0
void banjoactorBody_Slot9_helper(Entity* entity, GameWorld* world)
{
    if (!entity->reachPhantom)
        return;
    if (entity->pickedBodyTime != 0.0f)
    {
        entity->pickedBodyTime = CountDown(entity->pickedBodyTime, entity->frameTime);
        if (entity->pickedBodyTime == 0.0f)
        {
            entity->pickedVehicleTime = 0.0f;
            entity->pickedBody = nullptr;
            entity->pickedVehicle = nullptr;
        }
    }
    if (entity->pickedVehicleTime != 0.0f)
    {
        entity->pickedVehicleTime = CountDown(entity->pickedVehicleTime, entity->frameTime);
        if (entity->pickedVehicleTime == 0.0f)
            entity->pickedVehicle = nullptr;
    }
    Clear(&entity->reachableBodies);
    Clear(&entity->reachableVehicles);
    if (!Common_util_822012A8(entity))
        return;

    const bool online = g_isOnline != 0;
    const EntityAC8* const mind = entity->body;
    void* const held = entity->carriedBody;
    const int32_t heldId = banjoactor_util_82274000(held);
    const void* const ledge = mind->ledgeFound ? mind->ledgeBody : nullptr;
    const void* const ground = mind->contacts[0].isHit ? mind->contacts[0].body : nullptr;
    Entity* const ride = entity->ride;

    // The box it reaches from: its ride's, or what it holds as if it were where it stands.
    Vec4 centre = entity->position;
    Vec4 ownLow = centre;
    Vec4 ownHigh = centre;
    if (ride)
    {
        if (online)
            return;
        centre = HavokEntity_CenterOfMass(ride->rigidBody);
        Common_util_82216F80(ride->rigidBody, &ownLow, &ownHigh);
    }
    else if (held)
    {
        Vec4 low;
        Vec4 high;
        Common_util_82216F80(held, &low, &high);
        const Vec4 half = Scale(Sub(high, low), 0.5f);
        ownLow = Sub(centre, half);
        ownHigh = Add(centre, half);
    }

    Vec4 reach[2];
    int32_t kind;
    banjoactorBody_util_823CF3D8(reach, entity, &kind);
    const Vec4 moved{entity->reachCentre[0] - centre.x, entity->reachCentre[1] - centre.y,
                     entity->reachCentre[2] - centre.z, 0.0f};
    if (entity->reachKind != kind || moved.x * moved.x + moved.y * moved.y + moved.z * moved.z > kMovedSq)
    {
        hkpAabbPhantom_SetAabb(entity->reachPhantom, reach);
        entity->reachKind = kind;
        Vector3_Store(entity->reachCentre, centre);
    }

    const float range = ReachRange(entity);
    const Vec4 margin = Splat(range);
    for (int32_t i = 0; i < HavokPhantom_OverlapCount(entity->reachPhantom); ++i)
    {
        void* const body = HavokCollidable_Entity(HavokPhantom_OverlapCollidable(entity->reachPhantom, i));
        if (!body || body == ledge || HavokEntity_HasProperty(body, kPropertyNoReach))
            continue;
        auto* const other = static_cast<Entity*>(HavokEntity_UserData(body));
        if (!other)
            continue;
        if (online && ((g_slaveParty->state == kNetConnected &&!other->netObject) || !OnTeam(other, entity->player)))
            continue;
        if (other == entity || other == ride)
            continue;

        uint32_t flags = kActorReachFree;
        if (HavokEntity_HasProperty(body, kPropertyVehicle))
        {
            flags = kActorReachFree | kActorReachVehicle;
            if (Common_util_8223EBF0(other, 1) > 0)
            {
                if (!online)
                    continue;
                flags |= kActorReachNoAttach | kActorReachNoEdit;
            }
            if (online && entity->isGhost && !other->isGhost)
                continue;
            if ((other->noEditBlockCount || (other->vehicleFlags & kVehicleNoEdit)) && !online)
                flags |= kActorReachNoEdit;
        }
        if (HavokEntity_HasProperty(body, kProperty200B))
            flags |= kActorReach1000;
        if (HavokEntity_HasProperty(body, kProperty2025))
            flags |= kActorReach4000;
        if (body == held)
        {
            if (!(flags & kActorReachVehicle))
                continue;
            flags = (flags & ~(kActorReachHeld | kActorReachNoAttach | kActorReachFree)) | kActorReachHeld |
                    kActorReachNoAttach;
        }
        if (other->noCarryCount)
        {
            if (online && (flags & kActorReachVehicle))
                flags |= kActorReachHidden;
            else if (!(other->bodyFlags & kEntityAttachable))
                continue;
            flags &= ~static_cast<uint32_t>(kActorReachFree);
        }
        const uint8_t motion = HavokEntity_MotionType(body);
        if ((motion == 6 || motion == 7) && !(other->bodyFlags & kEntityReachWhenFixed))
        {
            if (!held || !(other->bodyFlags & kEntityAttachable))
                continue;
            flags = (flags & ~static_cast<uint32_t>(kActorReachFree)) | kActorReachFixed;
        }
        if (!held && body == ground && mind->bodyMode != 3 && mind->bodyMode != 4)
            continue;

        Vec4 low;
        Vec4 high;
        Common_util_82216F80(body, &low, &high);
        const Vec4 nearLow = Sub(low, margin);
        const Vec4 nearHigh = Add(high, margin);
        if (!Aabb_Overlaps(&ownLow, &ownHigh, &nearLow, &nearHigh))
            continue;
        const Vec4 half = Scale(Sub(high, low), 0.5f);
        const Vec4 middle = Add(low, half);

        ActorReachRecord record{};
        record.reattachRotation = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
        const bool heldVehicle = held && HavokEntity_HasProperty(held, kPropertyVehicle);
        if (!online && (ride || heldVehicle))
        {
            if (!(flags & kActorReachVehicle))
            {
                if (!(flags & kActorReachFixed))
                    continue;
            }
            else if (body != held)
            {
                Entity* to = other;
                Entity* carried = ride;
                if (heldVehicle)
                {
                    Entity* const own = entity->carriedEntity;
                    if ((own->vehicleFlags ^ other->vehicleFlags) & kVehicle2000)
                    {
                        flags |= kActorReachNoEdit;
                    }
                    else
                    {
                        if (own->blockGrid.sizesAreStale)
                            VehicleBlockGrid_UpdateBounds(&own->blockGrid);
                        if (other->blockGrid.sizesAreStale)
                            VehicleBlockGrid_UpdateBounds(&other->blockGrid);
                        const bool smaller = other->blockGrid.cellCount < own->blockGrid.cellCount;
                        if (smaller)
                            flags |= kActorReachSmaller;
                        to = smaller ? other : own;
                        carried = smaller ? own : other;
                    }
                }
                if (!(flags & kActorReachNoEdit))
                {
                    VehicleMessageReattach message{};
                    WorldMessage_Init(&message, kVehicleMsgCanCarriedBeReattached);
                    message.unk04 = carried;
                    message.carried = carried;
                    message.player = entity->player;
                    message.packedPosition = &record.reattachCell;
                    message.rotation = &record.reattachRotation;
                    Send(to, &message);
                    record.reattachAnswer = message.answer;
                }
                if (ride && !(record.reattachAnswer & 1))
                    continue;
            }
        }
        if (ride || InPlayersView(entity, middle, std::max(half.x, half.z)))
            flags |= kActorReachInView;

        float angles[3];
        Common_util_82217FD0(entity, angles);
        float yaw = 0.0f;
        Vector3_ToYaw(&yaw, Sub(middle, entity->position));
        record.body = body;
        record.entity = other;
        record.bodyId = banjoactor_util_82274000(body);
        Vector3_Store(record.boxMin, low);
        Vector3_Store(record.boxMax, high);
        record.angleFromBest = -1.0f;
        record.turnToIt = WrapAngle(angles[1] - yaw);
        record.heightAbove = middle.y - centre.y;
        record.groundDistance = LengthXZ(Sub(centre, middle));
        if (other == world->background)
            flags |= kActorReachLocalAvatar;
        if (HavokEntity_HasProperty(body, kProperty2022) && HavokEntity_PropertyValue(body, kProperty2022))
            flags |= kActorReach800;
        if (flags & kActorReachVehicle)
        {
            VehicleMessageInteractive message{};
            WorldMessage_Init(&message, kVehicleMsgInteractiveObjectQuery);
            message.asker = entity->carriedEntity;
            Send(other, &message);
            record.blockAnswer = static_cast<uint16_t>(message.freeContainerCount);
            record.vehicleBlockCount = static_cast<uint16_t>(message.blockCount);
        }
        if (held)
        {
            if (!record.blockAnswer && (heldId == -1 || record.bodyId != heldId))
                flags |= kActorReachNoAttach;
        }
        else if (HavokEntity_HasProperty(body, kProperty2024))
        {
            flags |= kActorReach2000;
        }
        record.flags = flags;
        if (!(flags & kActorReachNoAttach))
            *static_cast<ActorReachRecord*>(InlineArray_Push(&entity->reachableBodies)) = record;
        if ((flags & kActorReachVehicle) && (!(flags & kActorReachNoEdit) || (flags & kActorReachHidden)))
            *static_cast<ActorReachRecord*>(InlineArray_Push(&entity->reachableVehicles)) = record;
    }
    if (entity->reachableBodies.end != entity->reachableBodies.data)
        banjoactorBody_Slot9_helper_823CF4E0(&entity->reachableBodies, 0, held != nullptr, heldId, range);
    if (entity->reachableVehicles.end != entity->reachableVehicles.data)
        banjoactorBody_Slot9_helper_823CF4E0(&entity->reachableVehicles, 1, held != nullptr, heldId, range);
    banjoactorBody_Slot9_helper_823CF6A0(entity);
}
