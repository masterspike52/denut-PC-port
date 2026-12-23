#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "core/array.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/vector_constants.h"
#include "game/actuator.h"
#include "game/challenges.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_main.h"
#include "game/level_script.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/net_vehicle_fields.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"

namespace
{
constexpr uint32_t kFireButtons = 0x7000;
constexpr uint32_t kInvulnerableFlag = 0x10; // in a vehicle's vehicleFlags
constexpr float kNoDuration = -1.0f;
constexpr float kLeastSpreadDamage = 0.01f;

struct BlockFloatEvent
{
    uint32_t id;
    float value; // 0x04
};

// What a world's collisionEffects asset starts with; its values go by row, then column, two floats each.
struct CollisionDamageTable
{
    int32_t columnCount; // 0x00, the columns
    uint32_t rowCount;    // 0x04, the rows, which the game never reads
    int32_t speedScaledRowCount; // 0x08, the rows below it scale with the speed
    float minSpeed;              // 0x0C, the speeds in mph they scale from
    float maxSpeed;              // 0x10, and to
    float damages[1][2]; // 0x14, offline and online
};

void SendMessage(void* object, void* message)
{
    static_cast<WorldActorObject*>(object)->vf3(message);
}

bool IsLocal(MultiplayerObject* net, int32_t local)
{
    return net ? NetObj_IsLocal(net) : local != 0;
}

void EndEffect(Effect*& effect)
{
    if (!effect)
        return;
    effect->isActive = 0;
    effect->isFinished = 1;
    effect = nullptr;
}

const float* VehicleBlockGlobals(const Entity* vehicle)
{
    return vehicle->world->level->vehicleParams.blockGlobals;
}

uint32_t BlockCount(Entity* vehicle)
{
    if (vehicle->blockGrid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&vehicle->blockGrid);
    return vehicle->blockGrid.blockCount;
}

// What is left of the time after the step, 0 at the least.
float RunDown(float time, float step)
{
    return std::max(time - step, 0.0f);
}

VehicleBlockClass* BlockClass(VehicleBlock* block)
{
    return reinterpret_cast<VehicleBlockClass*>(block);
}
} // namespace

// 0x825D8840. A seat's block fires its first entry while the one in it holds A, B or X.
void Vehicle_GetClass_callback_helper_825D8840(Entity* vehicle, VehicleBlock* block)
{
    const Entity* const rider = reinterpret_cast<Entity_C40*>(block)->firstRider;
    const WorldPad* const pad = rider ? Common_util_8227D588(rider) : nullptr;
    const uint32_t buttons = pad ? pad->state.samples[pad->state.latestIndex].buttons & kFireButtons : 0;
    if (buttons)
        Common_util_8260FC20(block, vehicle, 0);
    else if (block->lastButtons)
        Vehicle_util_8260FD50(block, vehicle, 0);
    block->lastButtons = buttons;
}

// 0x825D88F8. Fires the block's entries whose buttons the vehicle's driver holds and stops the ones let go of.
void Vehicle_GetClass_callback_helper_825D88F8(Entity* vehicle, Entity* target, VehicleBlock* block)
{
    constexpr uint32_t kUsableDisabled = 8;  // in a block's flags
    constexpr uint32_t kUsableFlagged = 0x200;
    constexpr uint32_t kVehicleFlag = 2; // in the vehicle's vehicleFlags
    constexpr uint32_t kFramesAfterPause = 14;
    const Entity_18E8_08* pad = Common_util_82201350(vehicle, false);
    uint32_t buttons = 0;
    if (vehicle->disabledCount <= 0 || (block->flags & kUsableDisabled) ||
        ((vehicle->vehicleFlags & kVehicleFlag) && (block->flags & kUsableFlagged)))
    {
        if (pad)
            buttons = pad->samples[pad->latestIndex].buttons & kFireButtons;
    }
    else
    {
        pad = nullptr;
    }
    const auto count = static_cast<int32_t>(block->buttonEntryCount);
    for (int32_t i = 0; i < count; ++i)
    {
        const uint32_t mask = block->buttonEntries[i].buttons;
        const uint32_t held = pad && mask && (!g_isOnline || g_frameCount - g_pauseMenuCloseFrame > kFramesAfterPause)
                                  ? pad->samples[pad->latestIndex].buttons & mask
                                  : 0;
        if (held && !(vehicle->lockedButtons & held))
        {
            const uint32_t flags = vehicle->takenButtons & held;
            for (uint32_t button = 0; button < 3; ++button)
            {
                if ((flags & (0x1000u << button)) && static_cast<uint32_t>(i) == vehicle->buttonEntries[button] &&
                    Movie_SameAsset(&vehicle->buttonAssets[button], &block->asset))
                {
                    Common_util_8260FC20(block, target, i);
                    break;
                }
            }
        }
        else if (block->lastButtons & mask)
        {
            Vehicle_util_8260FD50(block, target, i);
        }
    }
    block->lastButtons = buttons;
}

// 0x825DC4F0. Whether the level's last value for the vehicle's player is 0; in a game each player has their own.
bool Common_util_825DC4F0(const Entity* vehicle)
{
    const WorldLevel* const level = vehicle->world->level;
    if (level->gameState && vehicle->ownerPlayer)
        return level->playerEndlessResources[Session_LookupPlayerValue(vehicle->ownerPlayer)] == 0;
    return level->endlessResources == 0;
}

// 0x825D8AC0. The vehicle's blockReadiness value for the key, 0 without one or while Common_util_825DC4F0 fails.
int32_t Vehicle_GetClass_callback_helper_825D8AC0(const Entity* vehicle, const uint32_t* key)
{
    if (!Common_util_825DC4F0(vehicle))
        return 0;
    const auto found = vehicle->blockReadiness->find(*key);
    return found == vehicle->blockReadiness->end() ? 0 : found->second;
}

// 0x825D9C00. Whether the block is a charged energy shield of the vehicle's, or without one whether it has any.
bool Vehicle_HasEnergyShield(const Entity* vehicle, const VehicleBlock* block)
{
    const Array* const shields = vehicle->chargedShields;
    if (!block)
        return Array_Count(shields) != 0;
    for (auto* it = reinterpret_cast<VehicleBlock* const*>(shields->begin);
         it < reinterpret_cast<VehicleBlock* const*>(shields->end); ++it)
    {
        if (*it == block)
            return true;
    }
    return false;
}

// 0x825DA550. Plays the wreck effect where the vehicle is, in place of the last one.
void Vehicle_SpawnDestructionDerbyDestroyedEffect(Entity* vehicle)
{
    if (vehicle->damageEffect)
    {
        Common_util_821ED860(vehicle->world->effectManager, vehicle->damageEffect);
        vehicle->damageEffect = nullptr;
    }
    const Vec4 position = vehicle->position;
    const Vec4 up{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
    AssetId effect;
    NamedAssets_Find("destructionDerbyDestroyedEffect", &effect);
    vehicle->damageEffect =
        World_SpawnEffect(vehicle->world, &effect, &position, kNoDuration, &up, nullptr, nullptr, nullptr);
}

// 0x821D3648. Takes the scaled damage off a local block and gives whether that broke it, else shakes it when heavy.
bool Vehicle_shared_821D3648(VehicleBlock* block, float damage)
{
    constexpr float kLeastHealth = 0.001f;
    constexpr float kHeavyDamage = 0.8f;
    constexpr float kShake = 0.31415927f;
    constexpr int32_t kEvent = 29;
    if (!IsLocal(block->netObject, block->isLocal) || block->maxHealth <= kLeastHealth)
        return false;
    const float* const globals = VehicleBlockGlobals(block->vehicle);
    const float taken = globals[1] * damage;
    const bool broken = taken >= block->health;
    block->health = std::max(block->health - taken, 0.0f);
    block->healDelay = globals[2];
    if (!broken && taken > kHeavyDamage)
    {
        block->flashTime = kShake;
        LevelScript* const script = Level_CurrentScript();
        if (script && script->isRecording && !script->isReplay)
        {
            if (const ScriptHandle* const entry = ScriptHandles_Find(&script->handles, block, 0))
            {
                BlockFloatEvent event{entry->id, block->flashTime};
                script->recorder->vf4(script, kEvent, &event);
            }
        }
    }
    block->healthChanged = 1;
    return broken;
}

// 0x825DA988. Damages the vehicle online or through its shields, else the block, which when broken comes off and
// with spread hands what it couldn't take to the blocks behind it.
void Vehicle_shared_825DA988(Entity* vehicle, VehicleBlock* block, float damage, const Vec4* normal,
                             bool spread, const CollisionContact* contact)
{
    constexpr uint16_t kVisitedCapacity = 10;
    if (vehicle->vehicleFlags & kInvulnerableFlag)
        return;
    if (BlockCount(vehicle) == 1 || (contact && (contact->flags & 1) && vehicle->unk36C))
        return;
    if (Array_Count(vehicle->chargedShields) || g_isOnline)
    {
        Vehicle_ApplyDamage(vehicle, damage, contact, false);
        return;
    }
    const float health = block->health;
    if (!Vehicle_shared_821D3648(block, damage))
        return;
    if (spread)
    {
        InlineArray visited;
        InlineArray_Init(&visited, sizeof(VehicleBlock*), kVisitedCapacity, 0);
        *static_cast<VehicleBlock**>(InlineArray_Push(&visited)) = block;
        Vehicle_shared_helper(vehicle, block, normal, std::max(damage - health, kLeastSpreadDamage), 0, &visited);
        InlineArray_Free(&visited);
    }
    vehicleBlock_DisconnectAll(block, true, false);
}

// 0x825DADF0. Damages the joined blocks not facing away from the normal, then theirs with what broken ones let
// through, 10 deep. The Xbox's check for blocks already visited compares addresses in the list, so it finds none.
void Vehicle_shared_helper(Entity* vehicle, VehicleBlock* block, const Vec4* normal, float damage,
                           uint8_t depth, InlineArray* visited)
{
    constexpr uint8_t kDeepest = 10;
    constexpr int32_t kMostPoints = 64;
    constexpr float kFacingAway = -0.5f;
    if (depth == kDeepest)
        return;
    float left[kMostPoints] = {};
    int32_t broken = 0;
    int32_t count = 0;
    for (const VehicleBlockPoint* point = block->points; point < block->pointsEnd && count < kMostPoints;
         ++point, ++count)
    {
        VehicleBlock* const other = point->joinedBlock;
        if (!other)
            continue;
        const Vec4 facing = Quat_Rotate(vehicle->rotation, point->facing);
        if (normal->x * facing.x + normal->y * facing.y + normal->z * facing.z <= kFacingAway)
            continue;
        *static_cast<VehicleBlock**>(InlineArray_Push(visited)) = other;
        const float health = other->health;
        if (Vehicle_shared_821D3648(other, damage))
        {
            ++broken;
            left[count] = std::max(damage - health, kLeastSpreadDamage);
        }
    }
    if (!broken)
        return;
    for (int32_t i = 0; i < count; ++i)
    {
        if (left[i] > 0.0f && block->points[i].joinedBlock)
            Vehicle_shared_helper(vehicle, block->points[i].joinedBlock, normal, left[i], depth + 1, visited);
    }
    for (int32_t i = 0; i < count; ++i)
    {
        if (left[i] > 0.0f && block->points[i].joinedBlock)
            vehicleBlock_DisconnectAll(block->points[i].joinedBlock, true, false);
    }
}

// 0x825DAAE0. Starts the vehicle's invulnerable time with its effect, stepping the count its machine sends of them.
void Vehicle_SpawnInvulnerableEffect(Entity* vehicle)
{
    constexpr int32_t kTimeIndex = 12; // vehicleBlockGlobals' 0x30
    if (IsLocal(vehicle->netObject, vehicle->isLocal) && vehicle->netObject)
    {
        NetField* const field = &VehicleFields(vehicle->netObject)->invulnerableSignal;
        const uint32_t end = field->desc->maxWord + 1;
        uint32_t next = static_cast<uint32_t>(field->vf14()) + 1;
        if (next >= end)
            next -= end;
        NetField_SetUIntInRange(field, next);
    }
    GameWorld* const world = vehicle->world;
    vehicle->repairTimeLeft = VehicleBlockGlobals(vehicle)[kTimeIndex];
    if (!world->effectManager)
        return;
    AssetId effect;
    NamedAssets_Find("fxInvulnerableVehicleEffect", &effect);
    // The Xbox's axis is v40 | v72; v40 isn't set, so it's taken as v72, the y axis.
    const Vec4 up{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
    EffectSpawnBlock block;
    std::memset(&block, 0, sizeof(block));
    block.axis = up;
    block.placedAxis = up;
    block.placementFlags[0] = 1;
    block.boneIndex = 0xFFFFFFFFu;
    block.marker = kEffectSpawnMarker;
    vehicle->repairEffect = Effect_Spawn(world->effectManager, &effect, &block, false, 0, nullptr, world->clock.time,
                                   kNoDuration, nullptr, nullptr);
}

// 0x822A2678. Orders contacts by the address of what touched them.
int Vehicle_util_callback(const void* a, const void* b)
{
    const auto left = reinterpret_cast<uintptr_t>(static_cast<const CollisionContact*>(a)->otherEntity);
    const auto right = reinterpret_cast<uintptr_t>(static_cast<const CollisionContact*>(b)->otherEntity);
    return left < right ? -1 : left > right;
}

// 0x822A0878. Sorts the entity's contacts by what touched it and makes their records again to match.
void Vehicle_util_822A0878(Entity* entity)
{
    CollisionInfo& info = entity->collisionInfo;
    if (info.contacts.end > info.contacts.data)
        std::qsort(info.contacts.data, info.contacts.count, info.contacts.elementSize, Vehicle_util_callback);
    info.records.count = 0;
    info.records.end = info.records.data;
    for (const CollisionContact* contact = InlineArray_Begin<CollisionContact>(info.contacts);
         contact < InlineArray_End<CollisionContact>(info.contacts); ++contact)
    {
        auto* const record = static_cast<CollisionContactRecord*>(InlineArray_PushZeroed(&info.records));
        record->flags = contact->flags;
        record->approachSpeed = contact->approachSpeed;
        record->otherEntity = contact->otherEntity;
    }
}

// 0x82385140. The damage the table's row does to the column's kind of block at the speed, 0 for row -2.
float Vehicle_util_82385140(const void* const* table, int32_t row, int32_t column, float speed, float scale)
{
    constexpr float kMphPerMetre = 2.2369974f;
    if (row == -2)
        return 0.0f;
    const auto* const damages = static_cast<const CollisionDamageTable*>(*table);
    float value = damages->damages[damages->columnCount * row + column][g_isOnline ? 1 : 0];
    if (value == 0.0f)
        return 0.0f;
    if (row < damages->speedScaledRowCount)
        value *= Math_Remap(speed * kMphPerMetre, damages->minSpeed, damages->maxSpeed, 0.0f, 1.0f);
    return value * scale;
}

// 0x825DAC70. Damages the vehicle by its new contacts: by each flagged 0x8000, and by the worst of each other object's.
void Vehicle_GetClass_callback_helper_825DAC70(Entity* vehicle)
{
    constexpr uint32_t kHandledFlag = 4;
    constexpr uint32_t kAlwaysFlag = 0x8000;
    Vehicle_util_822A0878(vehicle);
    const CollisionInfo& info = vehicle->collisionInfo;
    const auto* const records = InlineArray_Begin<CollisionContactRecord>(info.records);
    const void* const* const table = &vehicle->world->collisionEffects;
    const auto apply = [vehicle](const CollisionContact* contact, float damage) {
        Vehicle_shared_825DA988(vehicle, reinterpret_cast<VehicleBlock*>(Caff_Pointer(contact->part)),
                                damage, &contact->normal, true, contact);
    };
    const void* previous = nullptr;
    const CollisionContact* worst = nullptr;
    float most = 0.0f;
    for (const CollisionContactRecord* record = records; record < InlineArray_End<CollisionContactRecord>(info.records);
         ++record)
    {
        if (record->flags & kHandledFlag)
            continue;
        const CollisionContact* const contact = InlineArray_Begin<CollisionContact>(info.contacts) + (record - records);
        if (!contact->part)
            continue;
        const auto* const block = reinterpret_cast<const VehicleBlock*>(Caff_Pointer(contact->part));
        const float damage =
            Vehicle_util_82385140(table, contact->damageRow, block->damageColumn, contact->impulse, contact->damageScale);
        const bool same = contact->otherEntity == previous;
        previous = contact->otherEntity;
        if (contact->flags & kAlwaysFlag)
        {
            apply(contact, damage);
            continue;
        }
        if (same)
        {
            if (damage <= most)
                continue;
        }
        else if (worst && most > 0.0f)
        {
            apply(worst, most);
        }
        worst = contact;
        most = damage;
    }
    if (worst && most > 0.0f)
        apply(worst, most);
}

// 0x825DB100. Runs the invulnerable time down; on the vehicle's machine its health comes back meanwhile, and is full
// at the end.
void Vehicle_GetClass_callback_helper_825DB100(Entity* vehicle, float deltaTime)
{
    constexpr int32_t kRateIndex = 13; // vehicleBlockGlobals' 0x34, a percentage a second
    if (!IsLocal(vehicle->netObject, vehicle->isLocal))
    {
        if (vehicle->repairTimeLeft > 0.0f)
        {
            vehicle->repairTimeLeft = RunDown(vehicle->repairTimeLeft, vehicle->frameTime);
            if (vehicle->repairTimeLeft == 0.0f)
                EndEffect(vehicle->repairEffect);
        }
        return;
    }
    if (!(vehicle->vehicleFlags & kInvulnerableFlag))
        return;
    bool ended = false;
    if (vehicle->repairTimeLeft > 0.0f)
    {
        vehicle->repairTimeLeft = RunDown(vehicle->repairTimeLeft, vehicle->frameTime);
        ended = vehicle->repairTimeLeft == 0.0f;
    }
    if (ended)
    {
        vehicle->health = vehicle->maxHealth;
        vehicle->vehicleFlags &= ~kInvulnerableFlag;
        EndEffect(vehicle->repairEffect);
    }
    else
    {
        const float gained = VehicleBlockGlobals(vehicle)[kRateIndex] * vehicle->maxHealth * deltaTime * 0.01f;
        vehicle->health = std::min(gained + vehicle->health, vehicle->maxHealth);
    }
    Vehicle_UpdateDamageStage(vehicle);
}

// 0x825DB288. Health comes back once the time since the last damage is up; a disabled vehicle comes back, invulnerable
// for a while, once wreckTimeLeft is.
void Vehicle_GetClass_callback_helper_825DB288(Entity* vehicle, float deltaTime)
{
    constexpr int32_t kFirstRateIndex = 7; // vehicleBlockGlobals' 0x1C
    if (vehicle->wreckTimeLeft <= 0.0f)
    {
        vehicle->mendDelay = RunDown(vehicle->mendDelay, deltaTime);
        if (vehicle->mendDelay == 0.0f && vehicle->healthShare < 1.0f)
        {
            const float rate = VehicleBlockGlobals(vehicle)[vehicle->robofixCount + kFirstRateIndex];
            vehicle->health = std::min(rate * deltaTime + vehicle->health, vehicle->maxHealth);
            Vehicle_UpdateDamageStage(vehicle);
        }
        return;
    }
    vehicle->wreckTimeLeft = RunDown(vehicle->wreckTimeLeft, vehicle->frameTime);
    if (vehicle->wreckTimeLeft != 0.0f)
        return;
    Vehicle_util_825296F0(vehicle, false);
    --vehicle->disabledCount;
    for (Effect*& effect : vehicle->wreckEffects)
        EndEffect(effect);
    vehicle->vehicleFlags |= kInvulnerableFlag;
    Vehicle_SpawnInvulnerableEffect(vehicle);
}

// 0x825DB3C0. Online, hides the vehicle's damage from each viewport but its driver's, where it goes once recoverDelay
// is up.
void Vehicle_GetClass_callback_helper_825DB3C0(Entity* vehicle)
{
    constexpr int32_t kViewports = 2;
    constexpr float kFade = 0.5f;
    if (!g_isOnline)
        return;
    Profile* const player = Common_util_82200AA0(vehicle) ? vehicle->ownerPlayer : nullptr;
    if (!player || !player->isLocal)
    {
        vehicle->recoverDelay = 0.0f;
        Vehicle_util_825DB4D8(vehicle, -1, true, kFade);
        return;
    }
    for (int32_t viewport = 0; viewport < kViewports; ++viewport)
    {
        if (static_cast<int32_t>(Player_SlotFromController(player)) != viewport)
        {
            Vehicle_util_825DB4D8(vehicle, viewport, true, kFade);
            continue;
        }
        if (vehicle->recoverDelay > 0.0f)
            vehicle->recoverDelay = RunDown(vehicle->recoverDelay, vehicle->frameTime);
        if (vehicle->recoverDelay == 0.0f)
            Vehicle_util_825DB4D8(vehicle, viewport, false, 1.0f);
    }
}

// 0x825DB658. Takes the vehicles now attached; while it has a driver's seat or a driver it gains the new ones' blocks
// and loses the ones of those gone.
void Vehicle_GetClass_callback_helper_825DB658(Entity* vehicle, const InlineArray* attached)
{
    constexpr int32_t kDriverPart = 2;
    constexpr uint32_t kButtonFlag = 4;
    constexpr uint32_t kPairFlag = 0x10000;
    constexpr uint16_t kMostAttached = 20;
    bool isNew[kMostAttached] = {};
    InlineArray gone{};
    InlineArray_Init(&gone, sizeof(Entity*), kMostAttached, 0);
    InlineArray now{};
    InlineArray_Init(&now, sizeof(Entity*), kMostAttached, 0);
    InlineArray_Assign(attached, &now);
    InlineArray& current = vehicle->attachedList;
    uint32_t count = 0;
    for (Entity** it = InlineArray_Begin<Entity*>(now); it < InlineArray_End<Entity*>(now);)
    {
        if (*it == vehicle)
        {
            InlineArray_Remove(&now, it);
            continue;
        }
        Entity** const end = InlineArray_End<Entity*>(current);
        Entity** const found = std::find(InlineArray_Begin<Entity*>(current), end, *it);
        if (found < end)
            InlineArray_Remove_822ED9F0(&current, found);
        else
            isNew[count] = true;
        ++it;
        ++count;
    }
    InlineArray_Assign(&current, &gone);
    InlineArray_Assign(&now, &current);
    for (uint32_t i = 0; i < count; ++i)
    {
        if (!isNew[i])
            continue;
        Entity* const other = InlineArray_Begin<Entity*>(now)[i];
        if (Vehicle_util_825F6710(vehicle, kDriverPart, 0, 0) > 0)
        {
            for (const Entity_1498* entry = other->blocks; entry < other->blocksEnd; ++entry)
            {
                if (entry->flags & kButtonFlag)
                    Vehicle_util_825D8480(vehicle, entry->block);
            }
        }
        if (Common_util_8223EBF0(vehicle, kDriverPart) > 0)
        {
            for (const Entity_1498* entry = other->blocks; entry < other->blocksEnd; ++entry)
            {
                BlockClass(entry->block)->vf13(other);
                if (entry->flags & kPairFlag)
                    Vehicle_util_825D8D80(vehicle, entry->block);
            }
        }
    }
    for (Entity** it = InlineArray_Begin<Entity*>(gone); it < InlineArray_End<Entity*>(gone); ++it)
    {
        Entity* const other = *it;
        if (Vehicle_util_825F6710(vehicle, kDriverPart, 0, 0) > 0)
        {
            for (const Entity_1498* entry = other->blocks; entry < other->blocksEnd; ++entry)
            {
                if (entry->flags & kButtonFlag)
                    Vehicle_util_825D85A0(vehicle, entry->block);
            }
        }
        if (Common_util_8223EBF0(vehicle, kDriverPart) > 0)
        {
            for (const Entity_1498* entry = other->blocks; entry < other->blocksEnd; ++entry)
            {
                BlockClass(entry->block)->vf14(other);
                const auto entries = static_cast<int32_t>(entry->block->buttonEntryCount);
                for (int32_t i = 0; i < entries; ++i)
                    Vehicle_util_8260FD50(entry->block, other, i);
            }
        }
    }
    InlineArray_Free(&gone);
    InlineArray_Free(&now);
    vehicle->isAttached = 1;
    vehicle->isAttachedStale = 0;
    vehicle->isConnectedStale = 1;
}

// 0x825DB958. Adds the vehicle and those its flag 0x800 blocks connect it to, up to 20 and 5 steps away.
void Vehicle_CollectAttachedVehicles(Entity* vehicle, InlineArray* list, int32_t depth)
{
    constexpr uint16_t kMostAttached = 20;
    constexpr int32_t kDeepest = 5;
    constexpr uint32_t kConnectorFlag = 0x800;
    if (list->count >= kMostAttached)
        return;
    *static_cast<Entity**>(InlineArray_Push(list)) = vehicle;
    for (const Entity_1498* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if (!(entry->flags & kConnectorFlag))
            continue;
        VehicleMessageEntity message{};
        message.type = kVehicleMsgGetConnectedVehicle;
        SendMessage(entry->block, &message);
        if (!message.entity)
            continue;
        Entity** const end = InlineArray_End<Entity*>(*list);
        if (std::find(InlineArray_Begin<Entity*>(*list), end, message.entity) == end && depth + 1 < kDeepest)
            Vehicle_CollectAttachedVehicles(message.entity, list, depth + 1);
    }
}
