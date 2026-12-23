#include "game/vehicle_status.h"

#include <algorithm>
#include <cmath>
#include <new>

#include "assets/d3d_texture.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "game/actor_net_states.h"
#include "game/app.h"
#include "game/asset_handlers.h"
#include "game/challenges.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/ingame_view.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/net_message.h"
#include "game/net_vehicle_fields.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_shield.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/worlds.h"

using namespace vehicle_core;

namespace
{
// A vehicle's vehicleFlags bits.
constexpr uint32_t kStatusEMP = 1;
constexpr uint32_t kStatusFrozen = 2;
constexpr uint32_t kStatusRusting = 4;
constexpr uint32_t kStatusLessGrip = 0x200;

constexpr int32_t kLoopingSound = 4;
constexpr int32_t kMsgRustBallShouldExplode = 236; // objMsgId_Banjo_Avatar_RustBallShouldExplode
constexpr int32_t kWreckedStage = 3;
constexpr int32_t kMostTrails = 100;
constexpr int32_t kMostSplats = 10;

// Cues in "vehicledefaultsettings".
constexpr int32_t kFreezeCue = 4;  // 0x10
constexpr int32_t kThawCue = 5;    // 0x14
constexpr int32_t kRustingCue = 6; // 0x18

// The data from 0x82D8B044 on.
constexpr float kRustAmount = 0.93f;
constexpr float kRustSpeed = 0.9f;
constexpr float kRustFade = 0.2f;
int32_t s_playsRustingCue = 0; // 0x82D8B050, set, kRustingCue plays; nothing sets it
constexpr float kCreakSpeedLow = 2.0f;
constexpr float kCreakSpeedHigh = 20.0f;
constexpr float kCreakChanceLow = 0.035f;
constexpr float kCreakChanceHigh = 0.32f;
constexpr float kCreakVolumeLow = 0.9f;
constexpr float kCreakVolumeHigh = 1.0f;
constexpr float kLongestLessGrip = 6.0f;

const uint32_t* SettingsCue(const Entity* vehicle, int32_t index)
{
    return static_cast<const uint32_t*>(vehicle->world->level->vehicleParams.defaultSettings) + index;
}

const TextureAsset* Texture(const void* asset)
{
    return static_cast<const TextureAsset*>(asset);
}

void EndRust(Entity* vehicle)
{
    vehicle->vehicleFlags &= ~kStatusRusting;
    StopSound(&vehicle->rustEmitter);
    vehicle->rustRow = -1;
    vehicle->rustInterval = 0.0f;
    vehicle->rustDamageDelay = -1.0f;
}

// Overlays the vehicle by how rusted it is.
void ShowRust(Entity* vehicle, int32_t more)
{
    const WorldObjectHolder* const assets = vehicle->world->objectHolder;
    const float size = static_cast<float>(VehicleBlockGrid_GetMaxSize(&vehicle->blockGrid));
    const float reach = vehicle->rustAmount * size;
    Vehicle_shared_825FB960(vehicle, Texture(assets->rustOverlay), Texture(assets->rustNormalMap), reach - size * 0.5f, reach,
                            kRustAmount, &vehicle->rustStartCell, more, 0);
}

void ClearFrost(Entity* vehicle)
{
    const WorldObjectHolder* const assets = vehicle->world->objectHolder;
    Vehicle_shared_825FB960(vehicle, Texture(assets->iceOverlay), Texture(assets->iceNormalMap), 0.0f, 1.0f, 0.0f,
                            &vehicle->freezeStartCell, 0, 1);
}

// Whether the time was running and has just run out.
bool RunsOut(float* time, float step)
{
    if (*time == 0.0f)
        return false;
    *time = RunDown(*time, step);
    return *time == 0.0f;
}

VehicleDials* Dials(Profile* player)
{
    return static_cast<VehicleDials*>(Vehicle_util_82256990(g_app->layoutStack, player));
}
} // namespace

// 0x82234970
void Vehicle_GetClass_callback_helper_82234970(Entity* vehicle, VehicleBlock* block, float seconds,
                                               float cooldown)
{
    constexpr float kShieldDamage = 15.0f;
    if (vehicle->freezeCooldown > 0.0f)
        return;
    if (vehicle->activeShield)
    {
        vehicleBlockEnergyShield_AbsorbDamage(vehicle->activeShield, vehicle, kShieldDamage, 0);
        return;
    }
    if (vehicle->vehicleFlags & kStatusFrozen)
        return;
    vehicle->vehicleFlags |= kStatusFrozen;
    if (vehicle->freezeTimeLeft <= 0.0f)
        ++vehicle->disabledCount;
    Vehicle_util_825D8B80(vehicle);
    vehicle->freezeTimeLeft = seconds;
    vehicle->freezeCooldown = cooldown;
    vehicle->freezeQuarterTime = seconds * 0.25f;
    vehicle->thawCueDelay = std::max(seconds - 1.0f, 0.0f);
    vehicle->freezeStartCell = block->cell;
    if (vehicle->frozenEffect)
    {
        vehicle->frozenEffect->timeLeft = seconds;
    }
    else
    {
        vehicle->frozenEffect = new FxEffectFrozen(vehicle->world, vehicle, vehicle->freezeTimeLeft, block->transform.r[3]);
    }
    Vehicle_shared_825FB488(vehicle, SettingsCue(vehicle, kFreezeCue), false);
    vehicle->vehicleParts.gripScale = 0.1f;
}

// 0x824150D8. Tells every machine the vehicle was frozen from the block.
void Vehicle_GetClass_callback_helper_824150D8(Entity* vehicle, const VehicleBlock* block)
{
    constexpr int32_t kResendInterval = 300;
    MultiplayerObject* const net = vehicle->netObject;
    if (!net)
        return;
    const int32_t index = VehicleNetObj_FindBlockIndex(net, static_cast<const Entity_C40*>(block));
    for (const auto& [key, machine] : net->party->activeLinks)
    {
        auto* const message = new FreezeMessage;
        message->freezesBlock = 1;
        message->blockIndex = index;
        message->targetKey = net->key;
        Common_util_823DF0A0(message, kResendInterval);
        NetMachine* const peer = Common_util_8268C3F0(net->party, machine->key);
        Common_util_8269B890(net->party, message, Common_util_8268C608(peer));
    }
}

// 0x825FAB88
void Vehicle_GetClass_callback_helper_825FAB88(Entity* vehicle, float seconds, float grip)
{
    constexpr float kShieldDamage = 10.0f;
    if (vehicle->vehicleFlags & kStatusLessGrip)
        return;
    if (vehicle->activeShield)
    {
        vehicleBlockEnergyShield_AbsorbDamage(vehicle->activeShield, vehicle, kShieldDamage, 0);
        return;
    }
    vehicle->vehicleParts.gripScale = grip;
    vehicle->vehicleFlags |= kStatusLessGrip;
    vehicle->lessGripTimeLeft = std::min(seconds + vehicle->lessGripTimeLeft, kLongestLessGrip);
    const Entity* const rider = Common_util_82200AA0(vehicle);
    if (rider && rider->player && rider->player->isLocal)
        Vehicle_GetClass_callback_helper_825FB838(vehicle->world, Player_SlotFromController(rider->player));
}

// 0x825FB838. Splats the player's screen.
void Vehicle_GetClass_callback_helper_825FB838(GameWorld* world, uint32_t slot)
{
    ScreenDroplets* const effects = world->screenDroplets;
    for (int32_t left = static_cast<int32_t>(BlockMath::RandomUnit() * 4.0f + 8.0f); left; --left)
        Vehicle_util_82313A48(effects, 0.5f, 0.0f, slot);
    for (int32_t left = static_cast<int32_t>(BlockMath::RandomUnit() * 2.0f + 3.0f); left; --left)
        Vehicle_GetClass_callback_helper_82313D38(effects, slot);
}

// 0x82313A48. a and b are the green and blue of its colour.
void Vehicle_util_82313A48(ScreenDroplets* effects, float a, float b, uint32_t slot)
{
    if (effects->trailCount == kMostTrails)
        return;
    auto* const trail = static_cast<ScreenDropletTrail*>(Mem_AllocZeroed(sizeof(ScreenDropletTrail)));
    trail->next = effects->trails;
    ++effects->trailCount;
    effects->trails = trail;
    trail->age = 0.0f;
    trail->lifetime = BlockMath::RandomUnit() * 1.5f + 3.5f;
    trail->showAge = BlockMath::RandomUnit() * 0.5f + 0.5f;
    trail->growDelay = BlockMath::RandomUnit() * 1.5f + 0.25f;
    trail->size = BlockMath::RandomUnit() * 0.7f + 0.8f;
    const uint32_t green = std::min(static_cast<uint32_t>(std::nearbyint(a * 255.0f)), 255u);
    const uint32_t blue = std::min(static_cast<uint32_t>(std::nearbyint(b * 255.0f)), 255u);
    trail->viewport = static_cast<int32_t>(slot);
    trail->color = 0xFF0000 | (green << 8) | blue;

    auto* const segment = static_cast<ScreenDropletSegment*>(Mem_AllocZeroed(sizeof(ScreenDropletSegment)));
    trail->segments = segment;
    segment->startX = BlockMath::RandomUnit() * 2.0f - 1.0f;
    segment->startY = BlockMath::RandomUnit() * 2.0f - 1.0f;
    segment->speedX = BlockMath::RandomUnit() * 0.02f + effects->sidewaysSpeed - 0.01f;
    segment->speedY = -(BlockMath::RandomUnit() * 0.2f + 0.1f) * trail->size + std::fabs(segment->speedX);
    if (segment->speedY > 0.0f)
        segment->speedY = 0.0f;
    segment->endX = segment->speedX * 0.05f + segment->startX;
    segment->endY = segment->speedY * 0.05f + segment->startY;
}

// 0x82313D38
void Vehicle_GetClass_callback_helper_82313D38(ScreenDroplets* effects, uint32_t slot)
{
    ScreenDropletSplatList& list = effects->splatLists[static_cast<int32_t>(BlockMath::RandomUnit() * 3.0f)];
    if (list.splatCount == kMostSplats)
        return;
    auto* const splat = static_cast<ScreenDropletSplat*>(Mem_AllocZeroed(sizeof(ScreenDropletSplat)));
    splat->next = list.splats;
    ++list.splatCount;
    list.splats = splat;
    splat->height = BlockMath::RandomUnit() * 0.1f + 0.05f;
    splat->width = list.aspectRatio * splat->height;
    splat->centerX = BlockMath::RandomUnit() * 2.0f - 1.0f;
    splat->age = 0.0f;
    splat->centerY = BlockMath::RandomUnit() * 2.0f - 1.0f;
    splat->lifetime = BlockMath::RandomUnit() * 1.5f + 3.5f;
    splat->showAge = BlockMath::RandomUnit() * 0.5f + 0.5f;
    splat->color = 0xFF8000;
    splat->viewport = static_cast<int32_t>(slot);
    splat->angle = BlockMath::RandomUnit() * 6.2831855f - 3.1415927f;
}

// 0x825FB488. Plays the frost's cue at the vehicle; false with nothing to play.
bool Vehicle_shared_825FB488(Entity* vehicle, const uint32_t* cue, bool restart)
{
    if (!restart && vehicle->statusCue == cue && AudioEmitter_IsPlaying(&vehicle->statusEmitter))
        return true;
    vehicle->statusCue = nullptr;
    StopSound(&vehicle->statusEmitter);
    if (!cue || !*cue)
        return false;
    const Vec4 position = vehicle->position;
    Common_util_82261608(&vehicle->world->audioWorkspace, &vehicle->statusEmitter, cue, nullptr, kLoopingSound, &position, nullptr,
                         1.0f);
    vehicle->statusCue = cue;
    return true;
}

// 0x825FA748
void Vehicle_GetClass_callback_helper_825FA748(Entity* vehicle)
{
    for (const Entity_18E8* entry = vehicle->riderPads; entry; entry = entry->next)
    {
        if (!entry->isDriver || !Common_util_82206CB0(entry->rider))
            continue;
        Profile* const player = entry->rider->player;
        const bool fuel = !vehicle->hasUnlimitedFuel && vehicle->fuelBlockCount;
        if (VehicleDials* const dials = Dials(player))
            Vehicle_util_825D7688(dials, fuel);
        const bool ammo = !vehicle->hasUnlimitedAmmo && vehicle->ammoBlockCount;
        if (VehicleDials* const dials = Dials(player))
            Vehicle_util_825D76F0(dials, ammo);
    }
}

// 0x825FA950
void Vehicle_GetClass_callback_helper_825FA950(Entity* vehicle, void* message)
{
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarRemoved:
    {
        const Entity* const removed = static_cast<const VehicleMessageEntity*>(message)->entity;
        if (removed == vehicle)
        {
            vehicle->statusCue = nullptr;
            StopSound(&vehicle->statusEmitter);
            StopSound(&vehicle->rustEmitter);
        }
        // As on the Xbox the end is the one from before the removals.
        Entity** const end = InlineArray_End<Entity*>(vehicle->rustBalls);
        for (Entity** ball = InlineArray_Begin<Entity*>(vehicle->rustBalls); ball < end; ++ball)
        {
            if (*ball != removed)
                continue;
            InlineArray_Remove_822ED9F0(&vehicle->rustBalls, ball);
            if (vehicle->rustBalls.end == vehicle->rustBalls.data)
                EndRust(vehicle);
        }
        break;
    }
    case kVehicleMsgRustBallAttached:
    {
        auto* const rust = static_cast<VehicleMessageRustBall*>(message);
        if (vehicle->rustDamageDelay == -1.0f)
        {
            vehicle->rustRow = static_cast<int32_t>(rust->damageRow);
            vehicle->rustInterval = rust->damageInterval;
            vehicle->rustStartCell = Vehicle_shared_8260FEC8(vehicle, &rust->ball->position)->cell;
            vehicle->rustDamageDelay = vehicle->rustInterval;
        }
        vehicle->rustingCue = rust->cue;
        *static_cast<Entity**>(InlineArray_Push(&vehicle->rustBalls)) = rust->ball;
        vehicle->vehicleFlags |= kStatusRusting;
        rust->handled = 1;
        break;
    }
    case kVehicleMsgRustBallDetached:
    {
        auto* const rust = static_cast<VehicleMessageEntity*>(message);
        Vehicle_GetClass_callback_helper_825FB760(vehicle, rust->entity);
        rust->handled = 1;
        break;
    }
    case kObjMsgBanjoSceneVehicleBreakUp:
    {
        const auto* const parts = static_cast<const VehicleMessageBreakUp*>(message);
        if (parts->vehicle != vehicle)
            break;
        parts->newVehicle->rustAmount = vehicle->rustAmount;
        parts->newVehicle->rustChanged = 1;
        break;
    }
    case kObjMsgBanjoSceneVehicleMerge:
    {
        const auto* const parts = static_cast<const VehicleMessageBreakUp*>(message);
        parts->mergeTarget->rustAmount = std::max(parts->mergeTarget->rustAmount, parts->vehicle->rustAmount);
        parts->mergeTarget->rustChanged = 1;
        break;
    }
    default:
        break;
    }
}

// 0x825FB760
void Vehicle_GetClass_callback_helper_825FB760(Entity* vehicle, const Entity* ball)
{
    Entity** const end = InlineArray_End<Entity*>(vehicle->rustBalls);
    Entity** const found = std::find(InlineArray_Begin<Entity*>(vehicle->rustBalls), end, ball);
    if (found == end)
        return;
    InlineArray_Remove_822ED9F0(&vehicle->rustBalls, found);
    if (vehicle->rustBalls.end != vehicle->rustBalls.data)
        return;
    vehicle->rustAmount = 1.0f;
    EndRust(vehicle);
}

// 0x825FAC40. At most one spark a step, on a random block, until empTimeLeft has run down.
void Vehicle_UpdateEMPSparks(Entity* vehicle, float dt)
{
    if (!(vehicle->vehicleFlags & kStatusEMP))
        return;
    if (BlockMath::RandomUnit() <= dt * 4.0f)
    {
        const GameWorld* const world = vehicle->world;
        const float pick = BlockMath::RandomUnit() * static_cast<float>(vehicle->blockCount);
        if (world->effectManager)
        {
            AssetId id;
            NamedAssets_Find("fxEMPDisabledVehicleSparks", &id);
            // The Xbox's axis is v40 | v72; v40 isn't set, so it's taken as v72, the y axis.
            const Vec4 up{0.0f, 1.0f, 0.0f, 0.0f};
            const Vec4 position = vehicle->blocks[static_cast<int32_t>(pick)].block->transform.r[3];
            EffectSpawnBlock params{};
            params.position = position;
            params.axis = up;
            params.placedPosition = position;
            params.placedAxis = up;
            params.placementFlags[0] = 1;
            params.boneIndex = 0xFFFFFFFF;
            params.marker = kEffectSpawnMarker;
            Effect_Spawn(world->effectManager, &id, &params, false, 0, nullptr, world->clock.time, -1.0f, nullptr, nullptr);
        }
    }
    if (RunsOut(&vehicle->empTimeLeft, vehicle->frameTime))
        vehicle->vehicleFlags &= ~kStatusEMP;
}

// 0x825FAE48
void Vehicle_GetClass_callback_helper_825FAE48(Entity* vehicle, float dt)
{
    if (!(vehicle->vehicleFlags & kStatusRusting))
    {
        if (vehicle->rustAmount > 0.0f)
        {
            vehicle->rustAmount = std::max(vehicle->rustAmount - kRustFade * dt, 0.0f);
            ShowRust(vehicle, 0);
        }
        return;
    }

    for (uint32_t i = 0; i < vehicle->rustBalls.count; ++i)
        vehicle->rustDamageDelay = std::max(vehicle->rustDamageDelay - vehicle->frameTime, 0.0f);

    GameWorld* const world = vehicle->world;
    if (vehicle->rustingCue)
    {
        const float roll = BlockMath::RandomUnit();
        const float speed = BlockMath::Length3(vehicle->velocity);
        if (roll <= Math_Remap(speed, kCreakSpeedLow, kCreakSpeedHigh, kCreakChanceLow, kCreakChanceHigh))
        {
            World_PlayCue(world, &vehicle->rustingCue, &vehicle->position, nullptr,
                          BlockMath::RandomRange(kCreakVolumeLow, kCreakVolumeHigh));
        }
    }

    vehicle->rustAmount = kRustSpeed * dt + vehicle->rustAmount;
    ShowRust(vehicle, 1);
    if (vehicle->rustDamageDelay == 0.0f)
    {
        Vehicle_GetClass_callback_helper_825FB568(vehicle, vehicle->rustRow);
        vehicle->rustDamageDelay = vehicle->rustInterval;
        if (!Vehicle_GetClass_callback_helper_825FB6A8(vehicle))
        {
            Entity** const end = InlineArray_End<Entity*>(vehicle->rustBalls);
            for (Entity** ball = InlineArray_Begin<Entity*>(vehicle->rustBalls); ball < end; ++ball)
            {
                VehicleMessageInt message{};
                WorldMessage_Init(&message, kMsgRustBallShouldExplode);
                Send(*ball, &message);
            }
        }
    }

    const Vec4 position = vehicle->position;
    if (AudioEmitter_IsPlaying(&vehicle->rustEmitter))
    {
        Common_util_82204B98(&vehicle->rustEmitter, &position);
        return;
    }
    StopSound(&vehicle->rustEmitter);
    const uint32_t* const cue = SettingsCue(vehicle, kRustingCue);
    if (*cue && s_playsRustingCue)
        Common_util_82261608(&world->audioWorkspace, &vehicle->rustEmitter, cue, nullptr, kLoopingSound, &position, nullptr, 1.0f);
}

// 0x825FB218
void Vehicle_GetClass_callback_helper_825FB218(Entity* vehicle)
{
    constexpr float kFrostAmount = 0.9f;
    const float step = vehicle->frameTime;
    if (vehicle->vehicleFlags & kStatusFrozen)
    {
        if (vehicle->freezeTimeLeft < 0.0f || RunsOut(&vehicle->freezeTimeLeft, step))
        {
            vehicle->vehicleParts.gripScale = 1.0f;
            vehicle->vehicleFlags &= ~kStatusFrozen;
            --vehicle->disabledCount;
            vehicle->frozenEffect->endsWithTime = 1;
            vehicle->frozenTime = 0.0f;
            vehicle->frozenEffect = nullptr;
            ClearFrost(vehicle);
        }
        else
        {
            vehicle->frozenTime = step + vehicle->frozenTime;
            const bool grows = vehicle->freezeTimeLeft > vehicle->frozenTime;
            const float time = grows ? vehicle->frozenTime : vehicle->freezeTimeLeft;
            const WorldObjectHolder* const assets = vehicle->world->objectHolder;
            const float size = static_cast<float>(VehicleBlockGrid_GetMaxSize(&vehicle->blockGrid));
            const float reach = time / vehicle->freezeQuarterTime * size;
            Vehicle_shared_825FB960(vehicle, Texture(assets->iceOverlay), Texture(assets->iceNormalMap), reach - size * 0.3f,
                                    reach, kFrostAmount, &vehicle->freezeStartCell, grows, 1);
            vehicle->frozenEffect->timeLeft = vehicle->freezeTimeLeft;
        }
        if (RunsOut(&vehicle->thawCueDelay, step))
            Vehicle_shared_825FB488(vehicle, SettingsCue(vehicle, kThawCue), true);
    }
    else
    {
        RunsOut(&vehicle->freezeCooldown, step);
    }

    if (vehicle->rustChanged)
    {
        vehicle->rustChanged = 0;
        ClearFrost(vehicle);
    }
    if (AudioEmitter_IsPlaying(&vehicle->statusEmitter))
    {
        const Vec4 position = vehicle->position;
        Common_util_82204B98(&vehicle->statusEmitter, &position);
    }
}

// 0x825FB568. Online its own machine damages the vehicle as a whole.
void Vehicle_GetClass_callback_helper_825FB568(Entity* vehicle, int32_t row)
{
    int32_t count = 0;
    float damage = 0.0f;
    const Entity_1498* const end = vehicle->blocksEnd;
    for (const Entity_1498* entry = vehicle->blocks; entry < end; ++entry)
    {
        damage = Vehicle_util_82385140(&vehicle->world->collisionEffects, row, entry->block->damageColumn, 0.0f, 1.0f);
        if (!g_isOnline)
            Vehicle_shared_821D3648(entry->block, damage);
        ++count;
    }
    if (!g_isOnline || count <= 0 || !IsLocal(vehicle))
        return;
    if (!vehicle->netObject || !Vehicle_shared_825F3200(vehicle->netObject))
        Vehicle_ApplyDamage(vehicle, static_cast<float>(count) * damage, nullptr, true);
}

// 0x825FB6A8
bool Vehicle_GetClass_callback_helper_825FB6A8(const Entity* vehicle)
{
    if (g_isOnline && vehicle->netObject && Vehicle_shared_825F3200(vehicle->netObject))
        return false;
    return std::any_of(vehicle->blocks, vehicle->blocksEnd, [](const Entity_1498& entry) {
        return static_cast<int32_t>(entry.block->damageStage) < kWreckedStage;
    });
}

// 0x825F3200. Its own machine works it out for the others.
bool Vehicle_shared_825F3200(MultiplayerObject* net)
{
    constexpr float kNearlyGone = 0.2f;
    VehicleNetFields* const fields = VehicleFields(net);
    if (NetObj_IsLocal(net))
    {
        const bool nearlyGone = reinterpret_cast<const Entity*>(net->linkedObject)->healthShare < kNearlyGone;
        NetField_SetBool(&fields->removesRustballs, nearlyGone);
    }
    return fields->removesRustballs.vf14() != 0;
}

// 0x825FB960
void Vehicle_shared_825FB960(Entity* vehicle, const TextureAsset* overlay, const TextureAsset* normals, float low,
                             float high, float value, const uint32_t* cell, int32_t more, int32_t ask)
{
    D3DTexture* overlayTexture;
    D3DTexture* normalsTexture;
    const Entity_1498* const end = vehicle->blocksEnd;
    TextureResource_D3DTexture(overlay, &overlayTexture);
    TextureResource_D3DTexture(normals, &normalsTexture);
    for (const Entity_1498* entry = vehicle->blocks; entry < end; ++entry)
    {
        VehicleBlock* const block = entry->block;
        if (!block->model)
            continue;
        if (ask)
        {
            WorldMessageFreezeProperties message{};
            WorldMessage_Init(&message, kObjMsgBanjoVehicleBlockGetFreezeProperties);
            Send(block, &message);
            if (message.unk04)
                continue;
        }
        const uint32_t offset = PackedGridPos_Sub(*cell, block->cell);
        const int32_t x = PackedGridPos_X(offset);
        const int32_t y = PackedGridPos_Y(offset);
        const int32_t z = PackedGridPos_Z(offset);
        const float distance = std::sqrt(static_cast<float>(x * x + y * y + z * z));
        const float amount = Math_Remap(distance, low, high, value, 0.0f);
        RenderGraphInstance* const graph = block->model->renderGraph;
        if (more ? graph->overlayAmount > amount : amount > graph->overlayAmount)
            continue;
        graph->overlayAmount = amount;
        graph->overlayTexture = overlayTexture;
        graph->overlayNormalTexture = normalsTexture;
    }
}
