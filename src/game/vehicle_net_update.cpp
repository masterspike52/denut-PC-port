#include "game/vehicle_net_update.h"

#include <algorithm>
#include <cstdint>

#include "core/asset_id.h"
#include "core/bit_stream.h"
#include "core/caff.h"
#include "core/math.h"
#include "core/system_clock.h"
#include "game/actuator.h"
#include "game/avatar_step.h"
#include "game/challenges.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/info_point_display.h"
#include "game/input.h"
#include "game/level_shapes.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/net_vectors.h"
#include "game/net_vehicle_fields.h"
#include "game/party_party.h"
#include "game/profiles.h"
#include "game/ui.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/water_query.h"
#include "game/worlds.h"

namespace
{
constexpr int32_t kResources = 3;
constexpr float kResourceSteps = 25.0f; // what the "Resource" fields go up to
constexpr int32_t kDriverPart = 2;      // the kind of part its driver sits in

Entity* VehicleOf(const MultiplayerObject* net)
{
    return reinterpret_cast<Entity*>(net->linkedObject);
}

VehicleNetFields* FieldsOf(const MultiplayerObject* net)
{
    return static_cast<VehicleNetFields*>(net->fields);
}

bool Online()
{
    const UIManager* const manager = UIManager_Get();
    return g_isOnline && manager->isInLobby;
}

// The vehicle's pad, unless it or a vehicle attached to it is held.
const VehicleDriverPad* PadOf(const Entity* vehicle)
{
    if (vehicle->disabledCount > 0)
        return nullptr;
    for (Entity* const* it = vehicle->attached; it < vehicle->attachedEnd; ++it)
    {
        if ((*it)->disabledCount > 0)
            return nullptr;
    }
    return Vehicle_GetDriverPad(vehicle, false);
}

// The "Blue print is locked" value of the vehicle's local player in the "Party" party; true without one.
bool BlueprintLocked(const Entity* vehicle)
{
    const Profile* const owner = vehicle->ownerPlayer;
    if (!owner)
        return true;
    MultiplayerObjectCursor cursor;
    for (LocalNetPlayers_Begin(&cursor); !LocalNetPlayers_IsAtEnd(&cursor); ++cursor.current)
    {
        if (cursor.current->second->profile != owner)
            continue;
        const uint64_t xuid = NetPlayer_GetXuid(cursor.current->second);
        for (const auto& [key, player] : g_partyParty->netObjects->localObjectsByClass.at(1))
        {
            if (NetPlayer_GetXuid(player) == xuid)
                return static_cast<uint8_t>(static_cast<PartyPlayerFieldBlock*>(player->fields)->isBlueprintLocked.GetLocalValue()) != 0;
        }
        break;
    }
    return true;
}

void SendVehicle(MultiplayerObject* net, Entity* vehicle)
{
    constexpr uint32_t kTurnRateBits = 22;
    constexpr uint32_t kTurnRateBytes = 3;
    constexpr float kHealthSteps = 15.0f;
    constexpr float kLowHealth = 0.2f;
    VehicleNetFields* const fields = FieldsOf(net);

    const Vec4 position = vehicle->position;
    const Vec4 rotation = vehicle->rotation;
    NetField_WritePosition(&fields->position, &position.x);
    NetField_WriteRotation(&fields->rotation, &rotation);
    if (vehicle->rigidBody)
    {
        const Vec4 velocity = vehicle->velocity;
        const Vec4 turnRate = vehicle->angularVelocity;
        NetField_WriteVec3Mag7(&fields->linearVelocity, &velocity.x);
        const uint32_t packed = NetVec3Mag6_Pack(&turnRate.x);
        uint8_t bytes[kTurnRateBytes];
        fields->angularVelocity.CopyLocalBytes(bytes);
        BitStream stream{0, 0, bytes, kTurnRateBytes, bytes, kTurnRateBytes};
        BitStream_WriteBits(&stream, packed, kTurnRateBits);
        NetField_SetBytes3(&fields->angularVelocity, bytes);
    }
    if (!net->tellsLinks)
        avatar_SendNetChanges(vehicle);

    const float most[kResources] = {vehicle->fuelCapacity, vehicle->ammoCapacity, vehicle->thirdCapacity};
    for (int32_t i = 0; i < kResources; ++i)
    {
        const float steps = most[i] != 0.0f ? vehicle->resourcesLeft[i] / most[i] * kResourceSteps : 0.0f;
        NetField_SetByteInRange(&fields->resources[i], static_cast<uint8_t>(std::clamp(steps, 0.0f, kResourceSteps)));
    }

    const VehicleDriverPad* const pad = PadOf(vehicle);
    if (Vehicle_CountRiders(vehicle, 1) > 0 && pad)
    {
        const VehicleDriverPadSample& sample = pad->samples[pad->latestIndex];
        NetField_WriteQuantizedTriple(&fields->pad, sample.leftStick[0], sample.triggers[0], sample.triggers[1]);
    }

    // Any health at all goes as at least one step.
    const float health = vehicle->healthShare;
    auto steps = static_cast<uint8_t>(static_cast<int64_t>(health * kHealthSteps + 0.5f));
    if (!steps && health != 0.0f)
        steps = 1;
    NetField_SetByteInRange(&fields->damageLevel, steps);
    NetField_SetBool(&fields->removesRustballs, health < kLowHealth);
    NetField_SetBool(&fields->isBlueprintLocked, BlueprintLocked(vehicle));
}

// The block's rider in the vehicle's driver part, or null.
Entity* DriverOf(const Entity* vehicle)
{
    for (const VehiclePart* part = vehicle->parts; part < vehicle->partsEnd; ++part)
    {
        if (part->kind == kDriverPart)
            return part->block ? part->block->firstRider : nullptr;
    }
    return nullptr;
}

void TakeVehicle(MultiplayerObject* net, Entity* vehicle)
{
    constexpr float kResourceStep = 0.04f;
    constexpr float kHealthStep = 0.06666667f;
    constexpr float kMostDamage = 100.0f;
    VehicleNetFields* const fields = FieldsOf(net);

    const float most[kResources] = {vehicle->fuelCapacity, vehicle->ammoCapacity, vehicle->thirdCapacity};
    for (int32_t i = 0; i < kResources; ++i)
        vehicle->resourcesLeft[i] = most[i] * (static_cast<float>(static_cast<uint8_t>(fields->resources[i].GetLocalValue())) * kResourceStep);

    const float health = static_cast<float>(static_cast<uint8_t>(fields->damageLevel.GetLocalValue())) * kHealthStep;
    if (health > vehicle->healthShare)
        Vehicle_SetHealth(vehicle, vehicle->maxHealth * health);
    else
        Vehicle_ApplyDamage(vehicle, std::clamp(vehicle->healthShare - health, 0.0f, kMostDamage) * vehicle->maxHealth, nullptr,
                            false);

    const Entity* const driver = DriverOf(vehicle);
    if (!driver)
        return;
    PadState& pad = driver->pad->state;
    float steer;
    float left;
    float right;
    NetField_ReadQuantizedTriple(&fields->pad, &steer, &left, &right);
    PadSample& sample = pad.samples[pad.latestIndex];
    sample.leftX = steer;
    sample.leftTrigger = left;
    sample.rightTrigger = right;
}
} // namespace

// 0x825F0818
void VehicleNetObj_Step(MultiplayerObject* net)
{
    constexpr int32_t kConnected = 5;
    Entity* const vehicle = VehicleOf(net);
    if (!vehicle)
        return;
    if (vehicle->blockGrid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&vehicle->blockGrid);
    if (!vehicle->blockGrid.blockCount)
        return;
    VehicleNetObj_ApplyPendingFreeze(net);
    VehicleNetObj_DamageOutsideRegion(net);
    VehicleNetObj_WreckWhenDestroyed(net);
    VehicleNetObj_AddLivesBadge(net);
    vehicle->neverRecovers = net->isOutOrWrecked;
    if (NetObj_IsLocal(net))
        SendVehicle(net, vehicle);
    else
        TakeVehicle(net, vehicle);

    if (const auto* const action = static_cast<const HavokActionRigidBodyPhysics*>(vehicle->probeAction))
    {
        const bool local = NetObj_IsLocal(net);
        if (action->probe)
            action->probe->isEnabled = local ? 1 : 0;
    }
    if (net->vehicleFlags[0] || !vehicle->world)
        return;
    if (!NetObj_IsLocal(net) && net->party->state == kConnected && Online())
    {
        const Vec4 position = vehicle->position;
        AssetId id{};
        NamedAssets_Find("mpVehicleSpawn", &id);
        World_SpawnEffect(vehicle->world, &id, &position, 0.0f, nullptr, nullptr, nullptr, nullptr);
    }
    net->vehicleFlags[0] = 1;
}

// 0x825F1C50
void VehicleNetObj_ApplyPendingFreeze(MultiplayerObject* net)
{
    MultiplayerObject_VehicleFreeze& freeze = net->freeze.vehicleFreeze;
    if (!freeze.isSet || !net->linkedObject)
        return;
    VehicleMessageFreeze message{};
    WorldMessage_Init(&message, kVehicleMsgFreeze);
    message.duration = freeze.duration;
    message.refreezeDelay = freeze.refreezeDelay;
    message.notifiesRemotes = 0;
    const auto index = static_cast<uint32_t>(freeze.blockIndex);
    message.block = index < net->blocks.size() ? net->blocks[index] : nullptr;
    if (message.block)
        net->linkedObject->objectClass->handleMessage(net->linkedObject, &message);
    freeze.isSet = 0;
}

// 0x825F1D18
void VehicleNetObj_DamageOutsideRegion(MultiplayerObject* net)
{
    constexpr uint32_t kUnharmed = 0x10;
    constexpr float kPercent = 0.01f;
    if (!net->keptInRegion)
        return;
    Entity* const vehicle = VehicleOf(net);
    const Vec4 position = vehicle->position;
    const bool inside = LevelShape_ContainsPoint(&position, net->region) != 0;
    const uint64_t now = PausableTimer_GetElapsed(Multiplayer_GetPlayTimer());
    if (!inside && net->wasInRegion)
        net->outsideTime = now;
    if (inside)
    {
        net->outsideTime = 0;
        net->isOutOrWrecked = 0;
    }
    else
    {
        const float health = vehicle->healthShare;
        net->isOutOrWrecked = health != 0.0f;
        if (now - net->outsideTime >= static_cast<uint32_t>(1000 * net->damageInterval))
        {
            if (NetObj_IsLocal(net) && health > 0.0f && !(vehicle->vehicleFlags & kUnharmed))
            {
                const float damage = static_cast<float>(static_cast<uint32_t>(net->outsideDamage)) * kPercent;
                Vehicle_ApplyDamage(vehicle, vehicle->maxHealth * std::min(damage, health), nullptr, false);
            }
            net->outsideTime = now;
        }
    }
    net->wasInRegion = inside ? 1 : 0;
}

// 0x825F1E60
void VehicleNetObj_WreckWhenDestroyed(MultiplayerObject* net)
{
    constexpr uint32_t kWrecked = 0x100;
    if (!net->wrecksDestroyed && !net->mustWreck)
        return;
    Entity* const vehicle = VehicleOf(net);
    VehicleNetFields* const fields = FieldsOf(net);
    const bool dead = vehicle->healthShare == 0.0f;
    if (NetObj_IsLocal(net) && (dead || net->mustWreck))
    {
        NetField_SetBool(&fields->damagedEffect, true);
        net->isOutOrWrecked = 1;
    }
    if (static_cast<uint8_t>(fields->damagedEffect.GetLocalValue()) != 1)
        return;
    // The Xbox starts the effect over every update, which at a PC's rates never gets to show anything.
    if (!(vehicle->vehicleFlags & kWrecked) || !vehicle->damageEffect)
        Vehicle_SpawnDestructionDerbyDestroyedEffect(vehicle);
    if (vehicle->disabledCount <= 0)
    {
        net->wasWrecked = 1;
        ++vehicle->disabledCount;
    }
    vehicle->vehicleFlags |= kWrecked;
}

// 0x825F1F60
void VehicleNetObj_AddLivesBadge(MultiplayerObject* net)
{
    constexpr uint32_t kPlayerSlots = 2;
    if (!net->countsLives)
        return;
    Entity* const vehicle = VehicleOf(net);
    Profile* const owner = vehicle->ownerPlayer;
    if (!owner || net->hasLivesBadge || !vehicle->world)
        return;
    const WorldLevel* const level = vehicle->world->level;
    const float* const globals = level->vehicleParams.blockGlobals;
    const auto* const assets = reinterpret_cast<const AssetId*>(globals);
    ObjectHealthBadges* const badges = level->display->healthBadges;
    Object* const object = net->linkedObject;
    ObjectHealthBadges_Remove(badges, object);
    const bool here = owner->isLocal != 0;
    for (uint32_t slot = 0; slot < kPlayerSlots; ++slot)
    {
        const float fade = here && Player_SlotFromController(owner) == slot ? 0.0f : 1.0f;
        // The globals' 0x3C to 0x50.
        ObjectHealthBadges_Add(badges, static_cast<int32_t>(slot), object, 1, nullptr, &assets[15], &assets[16], &assets[17],
                      globals[20], fade, &assets[18], &assets[19]);
    }
    net->hasLivesBadge = 1;
}
