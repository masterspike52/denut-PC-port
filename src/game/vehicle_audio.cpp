#include "game/vehicle_audio.h"

#include <algorithm>
#include <cstdint>
#include <iterator>

#include "game/app.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/hud_indicators.h"
#include "game/ingame_scenes.h"
#include "game/ingame_view.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/multiplayer.h"
#include "game/physics_sounds.h"
#include "game/profiles.h"
#include "game/r1_audio.h"
#include "game/replay_saving.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_sounds.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"

using namespace vehicle_core;

namespace
{
constexpr int32_t kSurfaces = 25;
constexpr int32_t kLoopingSound = 4;
constexpr float kMostBlocks = 30.0f; // what "mass_amount_vehicle" goes up to
constexpr float kHeldMost = 100.0f;

// Words of "vehicledefaultsettings".
constexpr int32_t kImpactCue = 1;    // 0x04
constexpr int32_t kSlideCue = 2;     // 0x08
constexpr int32_t kToppleCue = 3;    // 0x0C
constexpr int32_t kBreakUpCue = 7;   // 0x1C
constexpr int32_t kBreakUpRumble = 9; // 0x24

const uint32_t* Settings(const Entity* vehicle)
{
    return static_cast<const uint32_t*>(vehicle->world->level->vehicleParams.defaultSettings);
}

int32_t FilledCells(Entity* vehicle)
{
    if (vehicle->blockGrid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&vehicle->blockGrid);
    return vehicle->blockGrid.filledCellCount;
}

float MassAmount(Entity* vehicle)
{
    return std::min(std::max(static_cast<float>(FilledCells(vehicle)), 0.0f), kMostBlocks);
}

void SetSlider(const AudioEmitterHandle& sound, const char* name, float value)
{
    AudioEmitter_SetSliderValue(sound.emitter, name, value);
    LevelScript_RecordCueSlider(sound.emitter, name);
}

bool IsHeld(const Entity* vehicle)
{
    return vehicle->editorCount > 0 || vehicle->isPickedUp;
}

// Whether someone who hears it drives the vehicle, and neither it nor one attached is frozen.
bool IsHeard(Entity* vehicle)
{
    constexpr uint8_t kLocalDriver = 2; // in an entity's entityKind
    const Entity* const rider = Vehicle_GetDriver(vehicle);
    if (!rider || (rider->entityKind != kLocalDriver && !Entity_IsLocalHumanPlayer(rider)))
        return false;
    if (vehicle->disabledCount > 0)
        return false;
    return std::none_of(vehicle->attached, vehicle->attachedEnd,
                        [](const Entity* attached) { return attached->disabledCount > 0; });
}

// Stops the sound unless it's still the wanted cue's.
void DropLoop(AudioEmitterHandle* sound, const uint32_t** cue, float* sent, const uint32_t* wanted)
{
    if (!*cue || (wanted && *wanted == **cue))
        return;
    AudioEmitter_Release(sound, true, 0);
    *sent = 0.0f;
    *cue = nullptr;
}

void StartLoop(Entity* vehicle, AudioEmitterHandle* sound, const uint32_t** cue, const uint32_t* wanted)
{
    if (*cue || !wanted || !*wanted)
        return;
    AudioEmitter_PlayCue(&vehicle->world->audioWorkspace, sound, wanted, vehicle, kLoopingSound, nullptr, nullptr, 1.0f);
    *cue = wanted;
}

void SendSlider(const AudioEmitterHandle& sound, const char* name, float value, float* sent)
{
    constexpr float kStep = 0.05f;
    if (value >= *sent - kStep && value <= *sent + kStep)
        return;
    SetSlider(sound, name, value);
    *sent = value;
}
} // namespace

// 0x82234FE0
void Vehicle_UpdateSounds(Entity* vehicle, float dt)
{
    constexpr float kBreakUpWait = 0.5f;
    if (vehicle->cutscene)
        return;
    const bool held = IsHeld(vehicle);
    if (held)
        vehicle->editingDuck = std::min(dt * 100.0f + vehicle->editingDuck, kHeldMost);
    else if (vehicle->editingDuck > 0.0f)
        vehicle->editingDuck = std::max(vehicle->editingDuck - dt * 200.0f, 0.0f);
    if (vehicle->blockSounds)
        BlockSounds_Update(vehicle->blockSounds, dt);
    if (vehicle->isBreakUpPlaying && !AudioEmitter_IsPlaying(&vehicle->breakUpEmitter))
        vehicle->isBreakUpPlaying = 0;
    if (held)
        vehicle->breakUpSoundDelay = kBreakUpWait;

    // Its blocks have just come apart into groups.
    if (vehicle->blockGroups.count > 1 && vehicle->lastGroupCount == 1 && vehicle->breakUpSoundDelay == 0.0f && !held && !vehicle->isBreakUpPlaying)
    {
        const uint32_t* const settings = Settings(vehicle);
        AudioEmitter_Release(&vehicle->breakUpEmitter, true, 0);
        AudioEmitter_PlayCue(&vehicle->world->audioWorkspace, &vehicle->breakUpEmitter, settings + kBreakUpCue, vehicle, 0,
                             &vehicle->position, nullptr, 1.0f);
        Vehicle_RumbleDriverPad(vehicle, settings + kBreakUpRumble);
        vehicle->isBreakUpPlaying = 1;
    }
    vehicle->breakUpSoundDelay = RunDown(vehicle->breakUpSoundDelay, vehicle->frameTime);
    vehicle->playedWheelSound = 0;
    Vehicle_UpdateRoadNoiseAudio(vehicle, dt);
    Vehicle_PlaySuspensionHitSound(vehicle);
}

// 0x825F9B90
void Vehicle_UpdateRoadNoiseAudio(Entity* vehicle, float dt)
{
    constexpr uint32_t kEntryWheel = 0x20;
    constexpr uint32_t kFlagsSlipping = 0x8000800; // in the wheel's answer
    constexpr float kLeastSpeed = 1.0f;            // in mph
    constexpr float kLeastSlip = 0.1f;
    constexpr float kSkidRate = 0.35f;
    constexpr float kLeastSkid = 0.001f;
    int32_t counts[kSurfaces]{};
    float skids[kSurfaces]{};
    int32_t most = 0;
    if (IsHeard(vehicle) && IsLocal(vehicle) && Vehicle_GetDriverPad(vehicle, false))
    {
        const VehicleBlockEntry* const end = vehicle->blocksEnd;
        for (const VehicleBlockEntry* entry = vehicle->blocks; entry < end; ++entry)
        {
            if (!(entry->flags & kEntryWheel))
                continue;
            VehicleMessageSurface message{};
            WorldMessage_Init(&message, kVehicleMsgGetContactedSurface);
            Send(entry->block, &message);
            if (message.surface == kSurfaces)
                continue;
            most = std::max(++counts[message.surface], most);
            float skid = message.skid;
            if (skid == 0.0f && vehicle->vehicleParts.speedMph > kLeastSpeed && (message.flags & kFlagsSlipping))
                skid = kLeastSlip;
            skids[message.surface] += skid;
        }
    }

    const uint32_t* roll = nullptr;
    const uint32_t* skid = nullptr;
    float skidding = 0.0f;
    if (most > 0)
    {
        const auto surface = static_cast<uint8_t>(std::find(counts, counts + kSurfaces, most) - counts);
        if (!vehicle->rollingSurface || counts[vehicle->rollingSurface] < most)
            vehicle->rollingSurface = surface;
        const SurfaceSound& row = static_cast<const SurfaceSound*>(vehicle->world->physics.surfaceSfx)[surface];
        if (vehicle->vehicleParts.speedMph > kLeastSpeed)
            roll = &row.wheelRollCue;
        const float step = dt * kSkidRate;
        const float wanted = skids[vehicle->rollingSurface] / static_cast<float>(most) - vehicle->skidEnergy;
        skidding = std::min(std::max(wanted, -step), step) + vehicle->skidEnergy;
        if (skidding > kLeastSkid)
            skid = &row.wheelSkidCue;
    }
    else
    {
        vehicle->skidEnergy = 0.0f;
        vehicle->rollingSurface = 0;
    }

    DropLoop(&vehicle->rollEmitter, &vehicle->rollCue, &vehicle->sentRollVolume, roll);
    DropLoop(&vehicle->skidEmitter, &vehicle->skidCue, &vehicle->sentSkidEnergy, skid);
    if (most <= 0)
        return;
    StartLoop(vehicle, &vehicle->rollEmitter, &vehicle->rollCue, roll);
    StartLoop(vehicle, &vehicle->skidEmitter, &vehicle->skidCue, skid);
    SendSlider(vehicle->rollEmitter, "RoadNoiseVolume",
               Math_Remap(vehicle->vehicleParts.speedMph, kLeastSpeed, 60.0f, 0.0f, 1.0f), &vehicle->sentRollVolume);
    SendSlider(vehicle->skidEmitter, "SkidEnergy", Math_Remap(skidding, kLeastSkid, 0.2f, 0.0f, 1.0f),
               &vehicle->sentSkidEnergy);
    vehicle->skidEnergy = skidding;
}

// 0x825FA048
void Vehicle_PlaySuspensionHitSound(Entity* vehicle)
{
    constexpr int32_t kSoundIndex = 2;
    constexpr float kLeastHit = 1.001f;
    constexpr float kWait = 0.5f;
    vehicle->suspensionSoundDelay = RunDown(vehicle->suspensionSoundDelay, vehicle->frameTime);
    if (IsHeard(vehicle) && Vehicle_GetDriverPad(vehicle, false) && vehicle->suspensionSoundDelay == 0.0f &&
        vehicle->hardestSuspensionHit > kLeastHit)
    {
        AudioEmitter_Release(&vehicle->suspensionEmitter, true, 0);
        AudioEmitter_PlayCue(&vehicle->world->audioWorkspace, &vehicle->suspensionEmitter, &vehicle->suspensionCue, vehicle, kSoundIndex,
                             nullptr, nullptr, 1.0f);
        SetSlider(vehicle->suspensionEmitter, "suspension_hit", Math_Remap(vehicle->hardestSuspensionHit, 1.0f, 5.0f, 0.0f, 100.0f));
        vehicle->suspensionSoundDelay = kWait;
    }
    vehicle->hardestSuspensionHit = 1.0f;
    vehicle->suspensionCue = 0;
}

// 0x825FA1C8
bool Vehicle_HasOwnContactSound(Entity* vehicle, const VehicleBlock* block)
{
    constexpr float kLeastWeight = 1.7f;
    if (vehicle->blockGrid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&vehicle->blockGrid);
    if (vehicle->blockGrid.blockCount > 1)
        return true;
    const bool rolls = reinterpret_cast<const PhysicsSound*>(g_physicsSounds)[block->collisionSoundIndex].usesVehicleSounds != 0;
    return rolls && FilledCells(vehicle) > 1 && block->weight > kLeastWeight;
}

// 0x825F9950
bool Vehicle_PlayImpactSound(Entity* vehicle, const VehicleBlock* block, float strength, float sharpness,
                             AudioEmitterHandle* sound)
{
    if (block && !Vehicle_HasOwnContactSound(vehicle, block))
        return false;
    const float mass = MassAmount(vehicle);
    AudioEmitter_PlayCue(&vehicle->world->audioWorkspace, sound, Settings(vehicle) + kImpactCue, vehicle, 0, nullptr, nullptr,
                         1.0f);
    SetSlider(*sound, "impact_force", strength * 10000.0f);
    SetSlider(*sound, "mass_amount_vehicle", mass);
    SetSlider(*sound, "impact_surface_sharpness", sharpness);
    return true;
}

// 0x825F9A98
bool Vehicle_PlaySlideSound(Entity* vehicle, const VehicleBlock* block,
                                           AudioEmitterHandle* sound)
{
    if (block && !Vehicle_HasOwnContactSound(vehicle, block))
        return false;
    const Vec4 position = vehicle->position;
    AudioEmitter_PlayCue(&vehicle->world->audioWorkspace, sound, Settings(vehicle) + kSlideCue, vehicle, 0, &position, nullptr,
                         1.0f);
    SetSlider(*sound, "mass_amount_vehicle", MassAmount(vehicle));
    return true;
}

// 0x8222DBB8
void Vehicle_GetToppleSound(Entity* vehicle, const uint32_t** cue, const char** slider, float* value)
{
    constexpr uint32_t kUpright = 0x408; // in vehicleState
    constexpr int32_t kMostCubes = 10;
    if (static_cast<uint32_t>(FilledCells(vehicle)) <= 2 || vehicle->vehicleParts.touchCounts[1] ||
        (vehicle->vehicleState & kUpright))
        return;
    *cue = Settings(vehicle) + kToppleCue;
    *slider = "vehicle_topple_cubes";
    *value = static_cast<float>(std::min(FilledCells(vehicle), kMostCubes));
}

// 0x825FA3A8
void Vehicle_UpdateDialsAndIndicators(Entity* vehicle, GameWorld* world)
{
    constexpr uint32_t kFramesPerChunk = 30;
    constexpr int32_t kIndicator = 57;
    ViewportLayoutStack* const view = g_app->layoutStack;
    for (const VehicleRiderPad* entry = vehicle->riderPads; entry; entry = entry->next)
    {
        const Entity* const rider = entry->rider;
        if (!Entity_IsLocalHumanPlayer(rider))
            continue;
        Profile* const player = rider->player;
        const VehicleSeat* const seat = rider->seat;
        if (entry->isDriver || (seat && seat->firstPoint && (seat->flags & 1)))
        {
            const bool mark = vehicle->resourceCameBack[0] != 0;
            vehicle->resourceCameBack[0] = 0;
            if (auto* const dials = static_cast<VehicleDials*>(IngameView_GetVehicleDialsScene(view, player)))
            {
                StatusDial* const fuel = StatusDial_FromHandle(dials->fuelDial);
                StatusDial_ValueToNeedle(fuel, vehicle->resourcesLeft[0], &fuel->targetNeedle);
                StatusDial_SetBandForValue(fuel, vehicle->fuelCapacity, false);
                if (mark)
                    fuel->pulses = 1;
                StatusDial* const ammo = StatusDial_FromHandle(dials->ammoDial);
                StatusDial_ValueToNeedle(ammo, vehicle->resourcesLeft[1], &ammo->targetNeedle);
                StatusDial_SetBandForValue(ammo, vehicle->ammoCapacity, false);
            }
        }

        // How much of its rewind the player has recorded.
        float recorded = 0.0f;
        if (Multiplayer_CanRewind())
        {
            const PlayerRewind& replay = PlayerRewinds_Get()->entries[player->padIndex];
            if (replay.isActive)
            {
                recorded = std::min(static_cast<float>(PlayerRewind_GetRecordCount(&replay)) /
                                        static_cast<float>(kFramesPerChunk * (replay.maxChunks - 1)),
                                    1.0f);
            }
        }
        if (auto* const rewind = static_cast<RewindDial*>(IngameView_GetRewindDialScene(view, player)))
        {
            StatusDial* const dial = StatusDial_FromHandle(rewind->rewindDial);
            StatusDial_ValueToNeedle(dial, recorded, &dial->targetNeedle);
        }
    }

    int32_t places = 0;
    if (vehicle->canShowIndicators && vehicle->seatCount)
    {
        places = Vehicle_CountPlaces(vehicle, 2, 1, 4);
        if (!places)
            places = Vehicle_CountPlaces(vehicle, 4, 1, 0);
        if (!places)
            places = Vehicle_CountPlaces(vehicle, 16, 1, 0);
    }
    HudIndicatorSet* const indicators = world->level->indicators.levelSet;
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player)
            continue;
        const auto pad = static_cast<uint32_t>(player->padIndex);
        const Entity* const entity =
            vehicle->canShowIndicators && !player->isAI && pad < std::size(world->players) ? world->players[pad].entity : nullptr;
        bool shown = false;
        if (entity && entity->ride == vehicle)
            shown = entity == Vehicle_GetDriver(vehicle) && IsLocal(vehicle) && vehicle->isSpecospyOut;
        else if (entity)
            shown = places > 0;
        if (shown && !vehicle->showsIndicator[slot])
        {
            HudIndicators_Add(world, indicators, player, reinterpret_cast<Object*>(vehicle), nullptr, kIndicator, 1, 0,
                              nullptr, false);
            vehicle->showsIndicator[slot] = 1;
        }
        else if (!shown && vehicle->showsIndicator[slot])
        {
            HudIndicators_Remove(indicators, player, reinterpret_cast<Object*>(vehicle), nullptr);
            vehicle->showsIndicator[slot] = 0;
        }
    }
}
