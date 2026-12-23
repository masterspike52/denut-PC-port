#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>

#include "core/array.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "core/thread_context.h"
#include "game/achievements.h"
#include "game/avatar.h"
#include "game/avatar_physics.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/hud_indicators.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/mp_objectives.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/object_grid.h"
#include "game/player_camera.h"
#include "game/profiles.h"
#include "game/rope_ends.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/vehicle_audio.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_core.h"
#include "game/vehicle_flight.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_net_update.h"
#include "game/vehicle_spawn.h"
#include "game/vehicle_status.h"
#include "game/world_effects.h"
#include "game/worlds.h"
#include "libraries/havok.h"

using namespace vehicle_core;

namespace
{
constexpr float kMostChameleonTime = 3.0f;
constexpr float kChameleonRate = 0.3334f; // flt_8210A434
constexpr int32_t kDriverPart = 2;

// vehicleState's bits 21, 22, 25, and the two that keep the stick from turning it.
constexpr uint32_t kStateRebuildBody = 0x200000;
constexpr uint32_t kStateRebuildConstraint = 0x400000;
constexpr uint32_t kStateHeldLevel = 0x2000000;
constexpr uint32_t kStateNoStick = 0x48;

// Of vehicleFlags.
constexpr uint32_t kStatusRobofix = 8;
constexpr uint32_t kStatusSlowed = 0x200;

// Where "vehicledefaultsettings" has the cues, in words.
constexpr int32_t kFuelStartCue = 22;
constexpr int32_t kFuelDoneCue = 23;
constexpr int32_t kAmmoStartCue = 27;
constexpr int32_t kAmmoDoneCue = 28;

const uint32_t* SettingsCue(const Entity* vehicle, int32_t index)
{
    return static_cast<const uint32_t*>(vehicle->world->level->vehicleParams.defaultSettings) + index;
}

const float* Settings(const Entity* vehicle)
{
    return static_cast<const float*>(vehicle->world->level->vehicleParams.defaultSettings);
}

bool AnyFrozen(const Entity* vehicle)
{
    return vehicle->disabledCount > 0 || std::any_of(vehicle->attached, vehicle->attachedEnd,
                                               [](const Entity* attached) { return attached->disabledCount > 0; });
}

template <typename Visitor>
void ForEachRider(const Entity* vehicle, Visitor visitor)
{
    for (const Entity_1220* part = vehicle->parts; part < vehicle->partsEnd; ++part)
    {
        for (Entity* const rider : {part->block->firstRider, part->block->secondRider, part->block->thirdRider})
        {
            if (rider)
                visitor(rider);
        }
    }
}

const Profile* DrivingPlayer(const Entity* vehicle)
{
    for (const Entity_1220* part = vehicle->parts; part < vehicle->partsEnd; ++part)
    {
        if (part->kind == kDriverPart)
            return part->block && part->block->firstRider ? part->block->firstRider->player : nullptr;
    }
    return nullptr;
}

// Raises or lowers the count that hides its riders from the world, with their indicators.
void SetRidersHidden(Entity* vehicle, bool hidden)
{
    constexpr uint8_t kHidden = 4;
    WorldLevel* const level = vehicle->world->level;
    for (Entity* rider = Vehicle_util_825F66B0(vehicle, nullptr, 1); rider;
         rider = Vehicle_util_825F66B0(vehicle, rider, 1))
    {
        uint8_t& flags = rider->body->flags->flags24;
        if (((flags & kHidden) != 0) == hidden)
            continue;
        if (rider->targetBox)
        {
            if (hidden)
                Common_util_823A0B18(rider->targetBox);
            else
                --rider->targetBox->removedCount;
        }
        flags = static_cast<uint8_t>(hidden ? flags | kHidden : flags & ~kHidden);
        const int32_t active = hidden ? 0 : 1;
        for (uint32_t slot = 0; slot < 2; ++slot)
        {
            if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
                EntityAvatarBoltHead_util_825129C0(&rider->world->level->indicators, player,
                                                   reinterpret_cast<Object*>(rider), nullptr, active);
        }
        if (level->gameIndicators)
            Vehicle_util_8253D040(rider, level->gameIndicators, active);
    }
}

void SetFadedWithRiders(Entity* vehicle, int32_t on)
{
    Common_util_8229D778(vehicle, on);
    ForEachRider(vehicle, [on](Entity* rider) { Common_util_8229D778(rider, on); });
}

// The world draws the chameleon effect in both viewports, this strong.
void ShowChameleon(GameWorld* world, float strength)
{
    world->chameleon.isRequested[0] = 1;
    world->chameleon.isRequested[1] = 1;
    world->chameleon.strength = std::min(std::max(strength, 0.0f), 1.0f);
}

float ChameleonShown(float part, float wave)
{
    return (part * 0.33333334f) * (wave * 0.30000001f + 0.59999996f) + 0.1f;
}

// Stops the sound and plays the cue in its place, unless it's playing already; false without a cue.
bool PlayInPlace(Entity* vehicle, AudioEmitterHandle* sound, const uint32_t** playing, const uint32_t* cue)
{
    constexpr int32_t kSoundIndex = 4;
    if (*playing == cue && AudioEmitter_IsPlaying(sound))
        return true;
    *playing = nullptr;
    StopSound(sound);
    if (!cue || !*cue)
        return false;
    const Vec4 position = vehicle->position;
    Common_util_82261608(&vehicle->world->audioWorkspace, sound, cue, nullptr, kSoundIndex, &position, nullptr, 1.0f);
    *playing = cue;
    return true;
}

void MoveSound(Entity* vehicle, AudioEmitterHandle* sound)
{
    if (!AudioEmitter_IsPlaying(sound))
        return;
    const Vec4 position = vehicle->position;
    Common_util_82204B98(sound, &position);
}

// Its achievements for speed, for the player who drives it.
void AwardSpeed(Entity* vehicle)
{
    const Entity* const driver = Common_util_82200AA0(vehicle);
    if (!driver || !Common_util_82206CB0(driver) || !driver->player)
        return;
    const float mph = std::fabs(Vehicle_GetClass_callback_helper_822BABA8(vehicle)) * kMphPerSpeed;
    if (vehicle->blockGrid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&vehicle->blockGrid);
    const uint32_t blocks = vehicle->blockGrid.blockCount;
    if (mph > 270.0f)
        Player_AwardAchievement(driver->player, 36);
    if (mph > 160.0f && blocks <= 5)
        Player_AwardAchievement(driver->player, 35);
    if (mph > 230.0f && blocks > 200)
        Player_AwardAchievement(driver->player, 34);
}

// 0x825EC5A0. The first hold moves its body to the rewind's filter layer, and the last one let go moves it back.
void UsesStr_vehiclerewindtexture_helper(Entity* vehicle, bool hold)
{
    constexpr uint32_t kRewindFilterInfo = 9;
    void* const body = vehicle->rigidBody;
    if (hold)
    {
        if (!vehicle->rewindHolds)
        {
            vehicle->rewindFilterInfo = HavokEntity_FilterInfo(body);
            HavokEntity_SetFilterInfo(body, kRewindFilterInfo);
            hkpWorld_UpdateCollisionFilterOnEntity(t_threadContext.world, body, 0, 1);
        }
        ++vehicle->rewindHolds;
    }
    else if (--vehicle->rewindHolds == 0)
    {
        HavokEntity_SetFilterInfo(body, vehicle->rewindFilterInfo);
        hkpWorld_UpdateCollisionFilterOnEntity(t_threadContext.world, body, 0, 1);
        vehicle->rewindFilterInfo = 0;
    }
}

// 0x821E7EF8. Starts or ends its rewind as isRewinding changes: a hologram over it and, when it's local, its body
// keyframed. At the end it takes the pose a replay entry left in replayPosition.
void UsesStr_vehiclerewindtexture(Entity* vehicle)
{
    constexpr int32_t kMotionDynamic = 1;
    constexpr int32_t kMotionKeyframed = 6;
    if (!vehicle->world)
        return;
    auto* const body = static_cast<Entity_758_D4*>(vehicle->rigidBody);
    if (vehicle->isRewinding)
    {
        if (vehicle->hasRewindStarted)
            return;
        vehicle->hasRewindStarted = 1;
        vehicle->hasReplayPose = 0;
        AssetId texture;
        NamedAssets_Find("vehiclerewindtexture", &texture);
        // The Xbox passes the unset v77 as the position, which goes unused with an entity given.
        vehicle->rewindHologram = new HologramEffect(vehicle->world, vehicle, &texture, nullptr, nullptr, nullptr, 0.0f, 10.0f,
                                             200.0f, 1.5f, 6.0f, Vec4{}, 1, 0, 0);
        UsesStr_vehiclerewindtexture_helper(vehicle, true);
        if (vehicle->netObject ? NetObj_IsLocal(vehicle->netObject) : vehicle->isLocal != 0)
        {
            hkpRigidBody_SetMotionType(body, kMotionKeyframed, 1, 0);
            vehicle->isRewindKeyframed = 1;
        }
        WorldMessage starting;
        WorldMessage_Init(&starting, kVehicleMsgRewindStarting);
        Send(vehicle, &starting);
        Vehicle_util_825D8B80(vehicle);
        return;
    }
    if (!vehicle->hasRewindStarted)
        return;
    if (vehicle->isRewindKeyframed == 1)
    {
        hkpRigidBody_SetMotionType(body, kMotionDynamic, 1, 0);
        vehicle->isRewindKeyframed = 0;
    }
    UsesStr_vehiclerewindtexture_helper(vehicle, false);
    if (vehicle->rewindHologram)
    {
        vehicle->rewindHologram->isStopped = 1;
        vehicle->rewindHologram = nullptr;
    }
    avatar_util_82217618(vehicle);
    if (vehicle->hasReplayPose)
    {
        banjoactor_util_822B0B20(vehicle, &vehicle->replayPosition, vehicle->replayAngles, &vehicle->replayVelocity, &vehicle->replayAngularVelocity, 1);
        vehicle->hasReplayPose = 0;
    }
    vehicle->hasRewindStarted = 0;
}
} // namespace

// 0x82220038. Its step before the physics.
void Vehicle_GetClass_callback_82220038(Entity* vehicle, GameWorld* world)
{
    const float dt = vehicle->frameTime;
    Vehicle_shared(vehicle);
    vehicle->skidLength = 0.0f;
    if (vehicle->waitsForBlocks && !Array_Count(vehicle->pendingBlocks))
    {
        Common_util_82384340(vehicle, 1);
        vehicle->waitsForBlocks = 0;
    }
    if (!vehicle->areControllersOff)
    {
        for (Entity_1060* const part : vehicle->controllers)
        {
            if (part)
                part->vf5(dt);
        }
        vehicle->hasGyroscopePower =
            vehicle->airPitchStrength > vehicle->baseAirPitchStrength + 0.1f || vehicle->airRollStrength > vehicle->baseAirRollStrength + 0.1f ? 1 : 0;
        vehicle->airPitchStrength = vehicle->baseAirPitchStrength;
        vehicle->airYawSpeed = vehicle->baseAirYawSpeed;
        vehicle->airRollStrength = vehicle->baseAirRollStrength;
        vehicle->airPushStrength = vehicle->baseAirPushStrength;
    }

    const uint8_t counts[4] = {vehicle->engineCount, vehicle->armedWeaponCount, vehicle->fuelBlockCount, vehicle->ammoBlockCount};
    Vehicle_GetClass_callback_helper_821D6068(vehicle);
    Vehicle_GetClass_callback_helper_8223F618(vehicle);
    if (vehicle->resourcesLeft[0] > 0.0f)
    {
        const float used = vehicle->engineFuelUse * dt;
        vehicle->fuelShare = vehicle->resourcesLeft[0] >= used ? 1.0f : vehicle->resourcesLeft[0] / used;
    }
    else
    {
        vehicle->fuelShare = 0.0f;
    }
    Entity_1498* const blocksEnd = vehicle->blocksEnd;
    for (Entity_1498* entry = vehicle->blocks; entry < blocksEnd; ++entry)
    {
        if (entry->flags & 1)
            reinterpret_cast<VehicleBlockClass*>(entry->block)->vf7(vehicle, dt);
        else
            vehicleBlock_util(entry->block, vehicle, dt);
    }
    if (!vehicle->areControllersOff)
    {
        for (Entity_1060* const part : vehicle->controllers)
        {
            if (part && part->activity != 0.0f)
                part->vf6(dt);
        }
        Vehicle_GetClass_callback_helper_821E5420(vehicle, dt);
        if (vehicle->controlsOffTime != 0.0f)
            vehicle->controlsOffTime = RunDown(vehicle->controlsOffTime, vehicle->frameTime);
    }
    Vehicle_GetClass_callback_helper_8223ECC8(vehicle, dt);
    if (counts[0] != vehicle->engineCount || counts[2] != vehicle->fuelBlockCount || counts[3] != vehicle->ammoBlockCount ||
        counts[1] != vehicle->armedWeaponCount)
        Vehicle_GetClass_callback_helper_825FA748(vehicle);
    Vehicle_GetClass_callback_helper_825FA3A8(vehicle, world);

    if (vehicle->missingBlocksFrames != -1 && --vehicle->missingBlocksFrames <= 0)
    {
        Entity_14B0* const end = InlineArray_End<Entity_14B0>(vehicle->missingBlocks);
        for (Entity_14B0* model = InlineArray_Begin<Entity_14B0>(vehicle->missingBlocks); model < end; ++model)
        {
            if (model->model)
            {
                DelayedRelease_Schedule(model->model);
                model->model = nullptr;
            }
        }
        vehicle->missingBlocks.count = 0;
        vehicle->missingBlocks.end = vehicle->missingBlocks.data;
    }

    Vehicle_GetClass_callback_helper_825E8E18(vehicle, dt);
    Vehicle_GetClass_callback_helper_8223E7F0(vehicle);
    Vehicle_GetClass_callback_helper_825EA058(vehicle, dt);
    if (vehicle->vehicleFlags & kStatusRobofix)
        Vehicle_GetClass_callback_helper_825EA750(vehicle);
    else
        vehicle->looksForMend = 1;
    Vehicle_GetClass_callback_helper_825EAA18(vehicle, dt);
    Vehicle_GetClass_callback_helper_825EAE00(vehicle, dt);
    Vehicle_GetClass_callback_helper_82234FE0(vehicle, dt);
    Vehicle_GetClass_callback_helper(vehicle);
    if (vehicle->spotlight != -1 && vehicle->spotlightsChanged)
        Vehicle_util_825EE8B8(vehicle, vehicle->spotlightWorld);
    if (vehicle->spotlight != -1)
        Vehicle_util(vehicle->spotlightWorld->environment, vehicle->spotlight, vehicle->transform, nullptr);
    Vehicle_UpdateEMPSparks(vehicle, dt);
    Vehicle_GetClass_callback_helper_825FAE48(vehicle, dt);
    Vehicle_GetClass_callback_helper_825FB218(vehicle);
    if ((vehicle->vehicleFlags & kStatusSlowed) && vehicle->lessGripTimeLeft != 0.0f)
    {
        vehicle->lessGripTimeLeft = RunDown(vehicle->lessGripTimeLeft, vehicle->frameTime);
        if (vehicle->lessGripTimeLeft == 0.0f)
        {
            vehicle->vehicleParts.gripScale = 1.0f;
            vehicle->vehicleFlags &= ~kStatusSlowed;
        }
    }
    Vehicle_GetClass_callback_helper_821E2970(vehicle);
    avatar_Slot5(vehicle, world);
    AwardSpeed(vehicle);
}

// 0x821ECA98. Its step after the physics.
void Vehicle_GetClass_callback_821ECA98(Entity* vehicle, GameWorld* world)
{
    const float dt = vehicle->frameTime;
    Vehicle_GetClass_callback_helper_8224EDF0(vehicle);
    Vehicle_GetClass_callback_helper_821D5868(vehicle, dt);
    if (vehicle->vehicleState & kStateRebuildBody)
    {
        Vehicle_util_825F6D48(vehicle, world);
        Vehicle_BuildPhysicsBody(vehicle, world);
        Vehicle_util_825F6FC0(vehicle, world);
        Vehicle_CreateBreakableConstraint(vehicle, world);
        vehicle->vehicleState &= ~kStateRebuildBody;
    }
    if (vehicle->vehicleState & kStateRebuildConstraint)
    {
        Vehicle_DestroyBreakableConstraint(vehicle, world);
        Vehicle_util_825F7290(vehicle, world);
        Vehicle_util_825F6FC0(vehicle, world);
        Vehicle_CreateBreakableConstraint(vehicle, world);
        vehicle->vehicleState &= ~kStateRebuildConstraint;
    }
    Vehicle_GetClass_callback_helper_82241E00(vehicle, world, dt);
    Vehicle_GetClass_callback_helper_825F7970(vehicle, dt);
    Vehicle_GetClass_callback_helper_8224E280(vehicle);
    Vehicle_GetClass_callback_helper_821E2A98(vehicle, dt);
    avatar_Slot6(vehicle, world);
    Vehicle_util_821ECCE8(vehicle);
    Entity_1498* const blocksEnd = vehicle->blocksEnd;
    for (Entity_1498* entry = vehicle->blocks; entry < blocksEnd; ++entry)
    {
        Vehicle_util_8260E3C0(vehicle, entry->block);
        if (entry->flags & 2)
            reinterpret_cast<VehicleBlockClass*>(entry->block)->vf8(vehicle, dt);
    }
    Vehicle_GetClass_callback_helper_8224E7D0(vehicle);
    Vehicle_GetClass_callback_helper_821D5D98(vehicle);
    Vehicle_GetClass_callback_helper_8224E5A8(vehicle);

    if (vehicle->isAttached && vehicle->rigidBody)
    {
        Common_util_82216F80(vehicle->rigidBody, &vehicle->vehicleBoxMin, &vehicle->vehicleBoxMax);
        vehicle->hasVehicleBox = HavokEntity_World(vehicle->rigidBody) ? 1 : 0;
        if (vehicle->hasVehicleBox)
        {
            Common_util_82216F80(vehicle->rigidBody, &vehicle->vehicleBoxMin, &vehicle->vehicleBoxMax);
            Entity** const end = InlineArray_End<Entity*>(vehicle->ropes);
            for (Entity** it = InlineArray_Begin<Entity*>(vehicle->ropes); it < end; ++it)
            {
                WorldMessageExtendedAabb box{};
                WorldMessage_Init(&box, kObjMsgBanjoAvatarGetExtendedAabb);
                Send(*it, &box);
                if (!box.hasBox)
                    continue;
                Vec4& min = vehicle->vehicleBoxMin;
                Vec4& max = vehicle->vehicleBoxMax;
                min = Vec4{std::min(min.x, box.boxMin.x), std::min(min.y, box.boxMin.y), std::min(min.z, box.boxMin.z),
                           std::min(min.w, box.boxMin.w)};
                max = Vec4{std::max(max.x, box.boxMax.x), std::max(max.y, box.boxMax.y), std::max(max.z, box.boxMax.z),
                           std::max(max.w, box.boxMax.w)};
            }
        }
    }
    UsesStr_vehiclerewindtexture(vehicle);
    if (vehicle->netObject)
        UsesStr_mpVehicleSpawn_825F0818(vehicle->netObject);
}

// 0x821E5420. How its driver's stick turns it in the air: the turn rate in airTurn and the push in airPush.
void Vehicle_GetClass_callback_helper_821E5420(Entity* vehicle, float dt)
{
    constexpr float kStickLeast = 0.1f;
    constexpr float kStickFar = 0.5f;
    constexpr float kStickMoved = 0.050000001f;
    constexpr float kAboutZero = 0.0099999998f;
    const Vec4 none{0.0f, 0.0f, 0.0f, 0.0f};
    Vec4& turn = vehicle->airTurn;
    Vec4& push = vehicle->airPush;
    const int32_t* const touching = vehicle->vehicleParts.touchCounts;
    int32_t others = 0;
    for (int32_t i = 2; i < 5; ++i)
    {
        if (touching[i] != -1)
            others += touching[i];
    }
    const Entity_18E8_08* const pad = AnyFrozen(vehicle) ? nullptr : Common_util_82201350(vehicle, true);
    if (!pad || (vehicle->vehicleState & kStateNoStick) || others > 0 || touching[1] > 0)
    {
        turn = none;
        push = none;
        vehicle->hasAirControl = 0;
        vehicle->facesStickYaw = 0;
        vehicle->stickTurnTime = 0.0f;
        vehicle->lastStick[0] = 0.0f;
        vehicle->lastStick[1] = 0.0f;
        return;
    }

    // The stick as the camera sees it, in the vehicle's own space.
    float stick[2] = {0.0f, 0.0f};
    Common_util_825DC418(vehicle, pad, stick);
    float x = 0.0f;
    float z = 0.0f;
    const Entity* const driver = Common_util_82200AA0(vehicle);
    if (const PlayerCamera* const camera = driver ? driver->camera : nullptr)
    {
        Vec4 orientation;
        Common_util_82261F10(&camera->camera, &orientation);
        const Vec4 seen = BlockMath::InverseRotate(
            vehicle->rotation, Quat_Rotate(orientation, Vec4{-stick[1], 0.0f, -stick[0], 0.0f}));
        x = seen.x;
        z = seen.z;
    }

    const auto* const params = static_cast<const float*>(vehicle->world->level->vehicleParams.fixedParams);
    turn = none;
    push = none;
    if ((vehicle->vehicleState & kStateHeldLevel) && !vehicle->hasGyroscopePower)
    {
        vehicle->stickTurnTime = 0.0f;
        if (std::fabs(z) > kStickLeast)
            push.x = -(vehicle->airPushStrength * z);
        if (std::fabs(x) > kStickLeast)
            push.z = vehicle->airPushStrength * x;
        float angles[3];
        if (std::fabs(z) > kStickFar || std::fabs(x) > kStickFar)
        {
            const Vec4 heading{-z, 0.0f, x, 0.0f};
            const bool firstMoved = vehicle->lastStick[0] < stick[0] - kStickMoved ||
                                    vehicle->lastStick[0] > stick[0] + kStickMoved;
            const bool secondStill = vehicle->lastStick[1] >= stick[1] - kStickMoved &&
                                     vehicle->lastStick[1] <= stick[1] + kStickMoved;
            if (firstMoved || secondStill)
            {
                Vector3_ToYaw(&vehicle->stickYaw, Quat_Rotate(vehicle->rotation, Vec3_Normalize(heading)));
                vehicle->facesStickYaw = 0;
            }
            bool facing = vehicle->facesStickYaw != 0;
            if (!facing)
            {
                Common_util_82217FD0(vehicle, angles);
                facing = Math_AngleDiffWithin(angles[1], vehicle->stickYaw, 0.2f);
            }
            if (facing)
            {
                vehicle->facesStickYaw = 1;
            }
            else
            {
                Common_util_82217FD0(vehicle, angles);
                const float yaw = Common_util_823665E0(angles[1], vehicle->stickYaw, vehicle->airYawSpeed, dt);
                turn.y = WrapAngle(yaw - angles[1]) / dt * BlockMath::Length3(heading);
            }
        }
        else
        {
            vehicle->facesStickYaw = 0;
        }
        Common_util_82217FD0(vehicle, angles);
        if (std::fabs(angles[0]) > kStickLeast)
            turn.x = (angles[0] >= 0.0f ? 1.0f : -1.0f) * vehicle->baseAirPitchStrength * -0.30000001f;
        if (std::fabs(angles[2]) > kStickLeast)
            turn.z = (angles[2] >= 0.0f ? 1.0f : -1.0f) * vehicle->baseAirRollStrength * -0.69999999f;
    }
    else
    {
        vehicle->facesStickYaw = 0;
        float eased = 1.0f;
        if (vehicle->airPitchStrength >= vehicle->baseAirPitchStrength + 0.1f)
        {
            vehicle->stickTurnTime = 0.0f;
        }
        else
        {
            vehicle->stickTurnTime += dt;
            eased = Math_Remap(vehicle->stickTurnTime, params[13], params[14], 0.0f, 1.0f);
        }
        if (std::fabs(z) > kStickLeast)
            turn.z = vehicle->airRollStrength * z * eased;
        if (std::fabs(x) > kStickLeast)
            turn.x = vehicle->airPitchStrength * x * eased;
        if (vehicle->hasGyroscopePower)
        {
            const float most = std::max(std::fabs(z), std::fabs(x));
            Vehicle_util_825E9480(vehicle, most * 0.2f, most * 0.1f);
        }
    }

    // A heavy vehicle turns less, and one that already goes that way fast enough isn't helped.
    if (vehicle->mass > params[10])
    {
        const float part = Math_Remap(vehicle->mass, params[10], params[11], 1.0f, params[12]);
        turn = BlockMath::Scale(turn, part);
        push = BlockMath::Scale(push, part);
    }
    if (BlockMath::Dot3(push, push) > kAboutZero &&
        std::fabs(BlockMath::Dot3(Vec3_Normalize(push), vehicle->velocity)) > params[19])
        push = none;
    if (BlockMath::Dot3(turn, turn) > kAboutZero &&
        std::fabs(BlockMath::Dot3(Vec3_Normalize(turn), vehicle->angularVelocity)) > params[20])
        turn = none;
    vehicle->lastStick[0] = stick[0];
    vehicle->lastStick[1] = stick[1];
    vehicle->hasAirControl =
        BlockMath::Dot3(turn, turn) > kAboutZero || BlockMath::Dot3(push, push) > kAboutZero ? 1 : 0;
}

// 0x825E8E18. Its trails follow it, and too much rumble rests its driver's pad for 5 seconds.
void Vehicle_GetClass_callback_helper_825E8E18(Entity* vehicle, float dt)
{
    const GameWorld* const world = vehicle->world;
    const Vec4 position = vehicle->position;
    Vehicle_SpawnDisabledSparks(vehicle, dt);
    if (Effect* const trail = vehicle->breakOffTrail)
    {
        if (world->clock.time >= vehicle->trailEndTime)
        {
            if (world->effectManager)
                Common_util_821ED860(world->effectManager, trail);
            vehicle->breakOffTrail = nullptr;
        }
        else
        {
            trail->placedPosition = position;
            trail->position = position;
        }
    }
    if (vehicle->shieldEffectInstance && vehicle->shieldEffect->isActive)
    {
        vehicle->shieldEffect->placedPosition = position;
        vehicle->shieldEffect->position = position;
    }
    vehicle->hasLastPosition = 1;
    vehicle->lastPosition = position;

    if (vehicle->hasRumbled)
        vehicle->rumbleTime = vehicle->frameTime + vehicle->rumbleTime;
    else if (vehicle->rumbleTime != 0.0f)
        vehicle->rumbleTime = RunDown(vehicle->rumbleTime, vehicle->frameTime);
    vehicle->hasRumbled = 0;
    if (vehicle->rumbleTime > 12.0f)
        vehicle->rumbleCooldown = 5.0f;
    if (vehicle->rumbleCooldown > 0.0f)
    {
        vehicle->rumbleCooldown = RunDown(vehicle->rumbleCooldown, vehicle->frameTime);
        if (vehicle->rumbleCooldown == 0.0f)
            vehicle->rumbleTime = 0.0f;
    }
}

// 0x825EA058. Its chameleon state: how much of it and its riders shows, and whether the world sees them.
void Vehicle_GetClass_callback_helper_825EA058(Entity* vehicle, float dt)
{
    constexpr float kFlicker = 8.3775797f;
    constexpr float kDriverSees = 0.40000001f; // flt_82100528
    constexpr float kSpeedShows = 0.02f;       // flt_82100640
    GameWorld* const world = vehicle->world;
    if (vehicle->isChameleonOn)
    {
        SetFadedWithRiders(vehicle, 1);
        if (vehicle->chameleonTime <= kMostChameleonTime)
        {
            const float wave = Math_Cos_8221C298(vehicle->chameleonTime * kFlicker);
            vehicle->chameleonShown = ChameleonShown(kMostChameleonTime - vehicle->chameleonTime, wave);
            ShowChameleon(world, vehicle->chameleonTime);
        }
        else
        {
            vehicle->chameleonShown = 0.1f;
            ShowChameleon(world, 1.0f);
        }
        vehicle->chameleonTime += dt;
        vehicle->chameleonEngine = std::min(dt * kChameleonRate + vehicle->chameleonEngine, 1.0f);
        SetRidersHidden(vehicle, true);
    }
    else
    {
        if (vehicle->isChameleonEnding)
        {
            SetFadedWithRiders(vehicle, 1);
            if (vehicle->chameleonTime <= kMostChameleonTime)
            {
                const float wave = Math_Sin_8221C130(vehicle->chameleonTime * kFlicker);
                vehicle->chameleonShown = ChameleonShown(vehicle->chameleonTime, wave);
                ShowChameleon(world, kMostChameleonTime - vehicle->chameleonTime);
            }
            else
            {
                world->chameleon.isRequested[0] = 1;
                world->chameleon.isRequested[1] = 1;
                vehicle->isChameleonEnding = 0;
                vehicle->chameleonShown = 1.0f;
            }
            vehicle->chameleonTime += dt;
        }
        else
        {
            SetFadedWithRiders(vehicle, 0);
            vehicle->chameleonShown = 1.0f;
            SetRidersHidden(vehicle, false);
        }
        vehicle->chameleonEngine = RunDown(vehicle->chameleonEngine, dt * kChameleonRate);
    }

    float* const shownTo[2] = {&vehicle->firstChameleonOpacity, &vehicle->secondChameleonOpacity};
    const bool active = vehicle->isChameleonOn || vehicle->isChameleonEnding;
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        float shown = 1.0f;
        if (active)
        {
            const Profile* const driver = DrivingPlayer(vehicle);
            if (Session_GetLocalPlayerInSlot(slot, false) == driver)
                shown = vehicle->chameleonShown + kDriverSees;
            else
                shown = std::min(BlockMath::Length3(vehicle->velocity) * kSpeedShows, 1.0f) * vehicle->chameleonSpeedShare +
                        vehicle->chameleonShown;
        }
        *shownTo[slot] = shown;
        ForEachRider(vehicle, [slot, shown](Entity* rider) { (slot ? rider->secondOpacity : rider->firstOpacity) = shown; });
    }
}

// 0x825EA750. The robofix's effect follows its block, and the block gets its health once the time is up.
void Vehicle_GetClass_callback_helper_825EA750(Entity* vehicle)
{
    VehicleBlock* const block = vehicle->mendedBlock;
    if (!g_isOnline && block)
    {
        if (vehicle->mendEffect)
        {
            const Vec4 position = block->transform.r[3];
            const Vec4 axis = Vehicle_util_825EA858(vehicle);
            Effect* const effect = vehicle->mendEffect->instance->ownerEffect;
            effect->position = position;
            effect->placedPosition = position;
            effect->axis = axis;
            effect->placedAxis = axis;
        }
        if (vehicle->mendTimeLeft == 0.0f)
        {
            block->healthChanged = 1;
            block->health = std::min(vehicle->mendShare * block->maxHealth + block->health, block->maxHealth);
            vehicle->mendedBlock = nullptr;
            vehicle->mendTimeLeft = vehicle->mendTime;
        }
    }
    vehicle->looksForMend = 1;
}

// 0x825EA858. The z axis its robofix's block is turned to, in the world.
Vec4 Vehicle_util_825EA858(const Entity* vehicle)
{
    return Quat_Rotate(vehicle->rotation, BlockMath::Direction(kBlockTurnZAxes[vehicle->mendedBlock->turn]));
}

// 0x825EAA18. An empty tank fills up again over time, sooner as its driver works the trigger up and down.
void Vehicle_GetClass_callback_helper_825EAA18(Entity* vehicle, float dt)
{
    MoveSound(vehicle, &vehicle->refuelEmitter);
    if (!vehicle->hasRefuelSettings)
    {
        const float* const settings = Settings(vehicle);
        vehicle->refuelBelow = settings[13];
        vehicle->refuelTime = settings[14];
        vehicle->refuelShare = settings[19];
        vehicle->leastRefuelSpeed = settings[15];
        vehicle->mostRefuelSpeed = settings[16];
        vehicle->refuelTurnGain = settings[17];
        vehicle->refuelSlowdown = settings[18];
        vehicle->refuelStickLow = settings[20];
        vehicle->refuelStickHigh = settings[21];
        vehicle->hasRefuelSettings = 1;
    }
    if (vehicle->replenisherCount)
        return;
    const float most = vehicle->fuelCapacity;
    if (most <= 0.0f)
    {
        vehicle->isRefuelling = 0;
        return;
    }
    if (!vehicle->isRefuelling)
    {
        if (vehicle->resourcesLeft[0] < vehicle->refuelBelow)
        {
            vehicle->isRefuelling = 1;
            vehicle->refuelTimeLeft = vehicle->refuelTime;
            vehicle->refuelSpeed = static_cast<int32_t>(vehicle->leastRefuelSpeed);
            vehicle->wasRefuelStickLow = 0;
            Vehicle_GetClass_callback_helper_825EAD28(vehicle, SettingsCue(vehicle, kFuelStartCue));
        }
        return;
    }
    if (vehicle->refuelTimeLeft > 0.0f)
    {
        const Entity_18E8_08* const pad = AnyFrozen(vehicle) ? nullptr : Common_util_82201350(vehicle, false);
        if (pad)
        {
            const float value = Common_util_825DC468(vehicle, pad, 1);
            const bool turned = vehicle->wasRefuelStickLow ? value > vehicle->refuelStickHigh : value < vehicle->refuelStickLow;
            if (turned)
            {
                vehicle->wasRefuelStickLow = vehicle->wasRefuelStickLow ? 0 : 1;
                vehicle->refuelSpeed = static_cast<int32_t>(vehicle->refuelTurnGain + static_cast<float>(vehicle->refuelSpeed));
            }
        }
        const auto slowed =
            static_cast<int32_t>(static_cast<float>(vehicle->refuelSpeed) - vehicle->refuelSlowdown * dt);
        vehicle->refuelSpeed = static_cast<int32_t>(
            std::min(std::max(static_cast<float>(slowed), vehicle->leastRefuelSpeed), vehicle->mostRefuelSpeed));
        vehicle->refuelTimeLeft -= static_cast<float>(vehicle->refuelSpeed) * dt;
        return;
    }
    const float given = vehicle->refuelShare * most;
    if (vehicle->resourcesLeft[0] >= given)
    {
        vehicle->refuelCue = nullptr;
        StopSound(&vehicle->refuelEmitter);
    }
    else
    {
        vehicle->resourcesLeft[0] = std::min(given, most);
        vehicle->resourceCameBack[0] = 1;
        Vehicle_GetClass_callback_helper_825EAD28(vehicle, SettingsCue(vehicle, kFuelDoneCue));
    }
    vehicle->isRefuelling = 0;
}

// 0x825EAD28. Plays the cue on its refuelEmitter.
bool Vehicle_GetClass_callback_helper_825EAD28(Entity* vehicle, const uint32_t* cue)
{
    return PlayInPlace(vehicle, &vehicle->refuelEmitter, &vehicle->refuelCue, cue);
}

// 0x825EAE00. And its ammo comes back once it's low.
void Vehicle_GetClass_callback_helper_825EAE00(Entity* vehicle, float dt)
{
    MoveSound(vehicle, &vehicle->reloadEmitter);
    if (!vehicle->hasReloadSettings)
    {
        const float* const settings = Settings(vehicle);
        vehicle->reloadBelow = settings[24];
        vehicle->reloadTime = settings[25];
        vehicle->reloadShare = settings[26];
        vehicle->hasReloadSettings = 1;
    }
    if (vehicle->replenisherCount)
        return;
    const float most = vehicle->ammoCapacity;
    if (most <= 0.0f)
    {
        vehicle->isReloading = 0;
        return;
    }
    if (!vehicle->isReloading)
    {
        if (vehicle->resourcesLeft[1] / most < vehicle->reloadBelow)
        {
            vehicle->reloadTimeLeft = vehicle->reloadTime;
            vehicle->isReloading = 1;
            Vehicle_GetClass_callback_helper_825EAF90(vehicle, SettingsCue(vehicle, kAmmoStartCue));
        }
        return;
    }
    if (vehicle->reloadTimeLeft > 0.0f)
    {
        vehicle->reloadTimeLeft -= dt;
        return;
    }
    const float given = vehicle->reloadShare * most;
    if (vehicle->resourcesLeft[1] >= given)
    {
        vehicle->reloadCue = nullptr;
        StopSound(&vehicle->reloadEmitter);
    }
    else
    {
        vehicle->resourcesLeft[1] = std::min(given, most);
        vehicle->resourceCameBack[1] = 1;
        Vehicle_GetClass_callback_helper_825EAF90(vehicle, SettingsCue(vehicle, kAmmoDoneCue));
    }
    vehicle->isReloading = 0;
}

// 0x825EAF90. Plays the cue on its reloadEmitter.
bool Vehicle_GetClass_callback_helper_825EAF90(Entity* vehicle, const uint32_t* cue)
{
    return PlayInPlace(vehicle, &vehicle->reloadEmitter, &vehicle->reloadCue, cue);
}
