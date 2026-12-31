#include "game/physics_audio.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>

#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/memory.h"
#include "game/collision_info.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/objects.h"
#include "game/physics_sounds.h"
#include "game/r1_audio.h"
#include "game/transitions.h"
#include "game/worlds.h"

extern int32_t g_impactSoundCount; // the impact sounds playing
extern int32_t g_scrapeSoundCount; // the scrape sounds playing

namespace
{
constexpr int kSlots = 3; // the impact, scrape and splash slots there are

// The indices AudioEmitter_PlayCue takes for a cue that plays once and one that loops.
constexpr int32_t kCueOnce = 0;
constexpr int32_t kCueLooping = 4;

// The tuning block at 0x82D9E248, which is only ever read. Its switches that are off are left out here.
constexpr int32_t kMaxImpacts = 10;           // 0x82D9E288
constexpr int32_t kMaxScrapes = 10;           // 0x82D9E28C
constexpr float kMinImpact = 0.5f;            // 0x82D9E298
constexpr float kMaxImpact = 100.0f;          // 0x82D9E29C
constexpr float kMostImpactForce = 0.35f;     // 0x82D9E2A0
constexpr float kDefaultSharpness = 7.5f;     // 0x82D9E2A4
constexpr float kFlag10000Sharpness = 0.0f;   // 0x82D9E2A8
constexpr float kMinScrapeSpeed = 0.5f;       // 0x82D9E2B4
constexpr float kMaxScrapeSpeed = 50.0f;      // 0x82D9E2B8
constexpr float kScrapeChangeRate = 1.0f;     // 0x82D9E2BC
constexpr float kRollFall = 200.0f;           // 0x82D9E2C0
constexpr float kCreakFall = 100.0f;          // 0x82D9E2C4
constexpr float kCreakFallTouching = 30.0f;   // 0x82D9E2C8
constexpr float kMinImpactRolling = 3.0f;     // 0x82D9E2CC
constexpr float kFlag8MinImpact = 8.0f;       // 0x82D9E2D4
constexpr float kFlag8Scale = 0.3f;           // 0x82D9E2D8
constexpr float kFlag10Scale = 0.3f;          // 0x82D9E2DC
constexpr float kFlag10000Scale = 10.0f;      // 0x82D9E2E0
constexpr float kRollHold = 0.3f;             // 0x82D9E2F4
constexpr float kMinRollSpin = 0.18f;         // 0x82D9E2F8
constexpr float kMinCreakSpin = 0.15f;        // 0x82D9E2FC
constexpr int32_t kRollSteps = 3;             // 0x82D9E300
constexpr float kMaxRollSpin = 10.0f;         // 0x82D9E308
constexpr float kMaxCreakSpin = 1.0f;         // 0x82D9E30C
constexpr float kMaxRollDot = 0.55f;          // 0x82D9E310
constexpr float kHeavyInWater = 4.0f;         // 0x82D9E318
constexpr float kSplashGrowTime = 0.1f;       // 0x82D9E31C
constexpr float kMinHeavySplash = 1.25f;      // 0x82D9E320
constexpr float kMaxHeavySplash = 7.0f;       // 0x82D9E324
constexpr float kLightSplashLow = 0.67f;      // 0x82D9E328
constexpr float kLightSplashHigh = 1.0f;      // 0x82D9E32C
constexpr float kHeavySplashLow = 0.2f;       // 0x82D9E330
constexpr float kHeavySplashHigh = 1.0f;      // 0x82D9E334
constexpr float kSplashDecay = 1.0f;          // 0x82D9E338
constexpr float kSprayDecay = 0.5f;           // 0x82D9E33C
constexpr float kHeavyWakeStart = 0.0f;       // 0x82D9E348
constexpr float kHeavyWakeStop = 0.0f;        // 0x82D9E34C

constexpr float kScrapeHold = 0.2f;
constexpr float kScrapeDeadBand = 0.02f;

// The cues in the havokwater_sfx asset.
constexpr int kWaterCueHeavyWake = 0;
constexpr int kWaterCueHeavySplash = 1;
constexpr int kWaterCueSpray = 2;
constexpr int kWaterCueLightSplash = 4; // 3 is a light body's wake, which PhysicsAudio_UpdateWater never starts

const uint32_t* WaterCue(int index)
{
    const uint32_t* const cues = static_cast<const uint32_t*>(g_waterCues);
    return cues ? &cues[index] : nullptr;
}

const PhysicsSound& SoundEntry(int32_t index)
{
    return reinterpret_cast<const PhysicsSound*>(g_physicsSounds)[index];
}

const SurfaceSound& SurfaceEntry(const GameWorld* world, uint8_t surface)
{
    return static_cast<const SurfaceSound*>(world->physics.surfaceSfx)[surface];
}

void SetSlider(void* sound, const char* name, float value)
{
    AudioEmitter_SetSliderValue(sound, name, value);
    LevelScript_RecordCueSlider(sound, name);
}

void Stop(AudioEmitterHandle* sound)
{
    AudioEmitter_Release(sound, true, 0);
}

void Play(const uint32_t* workspace, AudioEmitterHandle* sound, const uint32_t* cue, int32_t index,
          const Vec4& position)
{
    AudioEmitter_PlayCue(workspace, sound, cue, nullptr, index, &position, nullptr, 1.0f);
}

void Send(Object* object, WorldMessage* message)
{
    object->objectClass->handleMessage(object, message);
}

void Send(Entity* entity, WorldMessage* message)
{
    Send(reinterpret_cast<Object*>(entity), message);
}

void SendPlayingChildImpactSound(Object* part, AudioEmitterHandle* sound)
{
    WorldMessagePlayingChildImpactSound message{};
    message.type = kObjMsgAvatarPlayingChildImpactSound;
    message.sound = sound;
    Send(part, &message);
}

Vec4 Subtract(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec4 Quat_InverseRotate(const Vec4& q, const Vec4& v)
{
    return Quat_Rotate(Vec4{-q.x, -q.y, -q.z, q.w}, v);
}

float LargestAxis(const Vec4& v)
{
    return std::max({std::fabs(v.x), std::fabs(v.y), std::fabs(v.z)});
}

// The value less the step, but not below 0.
float CountDown(float value, float step)
{
    return std::max(value - step, 0.0f);
}

const CollisionContact& ContactOf(const CollisionInfo* info, const CollisionContactRecord* record)
{
    const ptrdiff_t index = record - InlineArray_Begin<CollisionContactRecord>(info->records);
    return InlineArray_Begin<CollisionContact>(info->contacts)[index];
}

Object* PartOf(const CollisionContact& contact)
{
    return reinterpret_cast<Object*>(Caff_Pointer(contact.part));
}

// Whether the contact's otherSurface is a "surface_sfx" row.
bool HasSurface(const CollisionContact& contact)
{
    return !(contact.flags & 0x400) && (contact.flags & 0x1000);
}

bool IsRollPlaying(const CollisionSounds* sounds)
{
    return sounds->roll && sounds->roll->isPlaying && !sounds->roll->isCreak;
}

bool IsCreakPlaying(const CollisionSounds* sounds)
{
    return sounds->roll && sounds->roll->isPlaying && sounds->roll->isCreak;
}

// 0x822A6EC8. Plays the cue in a slot whose impact is weaker, with the surface's own over it. Without a surface the
// sharpness is what the other body's entry says, unless one is given. Returns 0 when there's no slot for it.
int32_t PhysicsAudio_PlayImpact(CollisionSounds* sounds, Entity* entity, float impulse, float sharpness, int32_t index,
                                const uint32_t* cue, Object* part, uint8_t surface, bool useSurface, Entity* other,
                                Object* otherPart, const CollisionInfo* otherInfo, const Vec4& position,
                                const Vec4& rotation, const Vec4& point)
{
    GameWorld* const world = entity->world;
    const uint32_t* const workspace = &world->audioWorkspace;
    if (!sounds->impacts)
    {
        sounds->impacts = static_cast<CollisionImpactSound*>(Mem_AllocZeroed(sizeof(CollisionImpactSound) * kSlots));
        if (!sounds->impacts)
            return 0;
    }

    int32_t free = 0;
    while (free < sounds->slotCount && !(impulse > sounds->impacts[free].impulse))
        ++free;
    if (free >= sounds->slotCount)
        return 0;
    CollisionImpactSound& slot = sounds->impacts[free];
    Stop(&slot.impactEmitter);
    Stop(&slot.surfaceEmitter);
    Stop(&slot.objectEmitter);

    const float force = std::min(Math_Remap(impulse, kMinImpact, kMaxImpact, 0.0f, 1.0f), kMostImpactForce);
    if (sounds->playsWithoutSlots)
    {
        void* const sound = World_PlayCue(world, cue, &point, nullptr, 1.0f);
        SetSlider(sound, "impact_force", force * 10000.0f);
        return 1;
    }

    if (slot.impulse == 0.0f)
        ++g_impactSoundCount;
    Play(workspace, &slot.impactEmitter, cue, kCueOnce, point);
    SetSlider(slot.impactEmitter.emitter, "impact_force", force * 10000.0f);

    if (sharpness <= -0.1f)
    {
        if (useSurface)
        {
            sharpness = SurfaceEntry(world, surface).sharpness;
        }
        else
        {
            sharpness = kDefaultSharpness;
            if (other && otherInfo)
            {
                const int32_t otherIndex = PhysicsAudio_FindSoundAtPoint(other, &otherInfo->sounds, otherPart, otherInfo->position,
                                                              otherInfo->rotation, point);
                if (otherIndex > -1 && SoundEntry(otherIndex).hasSurfaceSharpness)
                    sharpness = SoundEntry(otherIndex).surfaceSharpness;
            }
        }
    }
    SetSlider(slot.impactEmitter.emitter, "impact_surface_sharpness", sharpness);

    if (useSurface)
    {
        const SurfaceSound& row = SurfaceEntry(world, surface);
        if (row.impactCue)
        {
            Play(workspace, &slot.surfaceEmitter, &row.impactCue, kCueOnce, point);
            SetSlider(slot.surfaceEmitter.emitter, "impact_force", force * 10000.0f);
        }
    }

    if (part)
        SendPlayingChildImpactSound(part, &slot.impactEmitter);
    if (!sounds->objectPlayedImpact)
    {
        WorldMessagePlayObjectImpact message{};
        message.type = kObjMsgAvatarPlayObjectImpact;
        message.part = part;
        message.strength = force;
        message.sharpness = sharpness;
        message.sound = &sounds->objectImpactEmitter;
        Send(entity, &message);
        sounds->objectPlayedImpact = message.wasPlayed;
    }

    slot.impulse = impulse;
    slot.localPoint = Quat_InverseRotate(rotation, Subtract(point, position));
    slot.soundEntry = index;
    return 1;
}

// 0x822A6CB0. Plays the contact's impact if it's harder than min; nonzero when it did.
int32_t PhysicsAudio_TryPlayContactImpact(CollisionSounds* sounds, const CollisionInfo* info, Entity* entity,
                                          const CollisionContactRecord* record, float min, const Vec4& position,
                                          const Vec4& rotation)
{
    const uint32_t flags = record->flags;
    if (flags & 2)
        return 0;
    float impulse = record->approachSpeed;
    if (flags & 8)
    {
        if (impulse < kFlag8MinImpact)
            return 0;
        impulse *= kFlag8Scale;
    }
    else if (flags & 0x10)
    {
        impulse *= kFlag10Scale;
    }
    else if (flags & 0x10000)
    {
        impulse *= kFlag10000Scale;
    }
    if (impulse < min)
        return 0;
    if ((flags & 1) && sounds->holdCount)
        return 0;

    const CollisionContact& contact = ContactOf(info, record);
    const int32_t index = PhysicsAudio_FindSoundAtPoint(entity, sounds, PartOf(contact), position, rotation, contact.point);
    if (index <= -1)
        return 0;
    const PhysicsSound& entry = SoundEntry(index);
    if ((contact.flags & 8) && !entry.soundsFlaggedContacts)
        return 0;
    if (!entry.impactCue)
        return 0;

    const float sharpness = (contact.flags & 0x10000) ? kFlag10000Sharpness : -1.0f;
    return PhysicsAudio_PlayImpact(sounds, entity, impulse, sharpness, index, &entry.impactCue, PartOf(contact),
                                   contact.otherSurface, HasSurface(contact), static_cast<Entity*>(contact.otherEntity),
                                   reinterpret_cast<Object*>(Caff_Pointer(contact.otherPart)), contact.otherInfo, position,
                                   rotation, contact.point);
}

// 0x822A73E0. Keeps the impacts' sounds at the points they hit as the body moves, and frees the slots that finished.
void PhysicsAudio_UpdateImpactVoices(CollisionSounds* sounds, const Vec4& position, const Vec4& rotation)
{
    for (int32_t i = 0; i < sounds->slotCount; ++i)
    {
        CollisionImpactSound& slot = sounds->impacts[i];
        if (slot.impulse == 0.0f)
            continue;
        const bool playing = AudioEmitter_IsPlaying(&slot.impactEmitter);
        const bool objectPlaying = AudioEmitter_IsPlaying(&slot.objectEmitter);
        const bool surfacePlaying = AudioEmitter_IsPlaying(&slot.surfaceEmitter);
        const Vec4 offset = Quat_Rotate(rotation, slot.localPoint);
        const Vec4 point{position.x + offset.x, position.y + offset.y, position.z + offset.z,
                         position.w + offset.w};
        if (playing)
            AudioEmitter_SetPosition(&slot.impactEmitter, &point);
        else
            Stop(&slot.impactEmitter);
        if (!objectPlaying)
            Stop(&slot.objectEmitter);
        if (surfacePlaying)
            AudioEmitter_SetPosition(&slot.surfaceEmitter, &point);
        else
            Stop(&slot.surfaceEmitter);
        if (!playing && !objectPlaying && !surfacePlaying)
        {
            --g_impactSoundCount;
            slot.impulse = 0.0f;
            slot.soundEntry = -1;
        }
    }

    if (sounds->objectPlayedImpact && !AudioEmitter_IsPlaying(&sounds->objectImpactEmitter))
    {
        Stop(&sounds->objectImpactEmitter);
        sounds->objectPlayedImpact = 0;
    }
}

// Stops a scrape that plays, and the object's sliding sound with the last of them.
void StopScrape(CollisionSounds* sounds, CollisionScrapeSound* slot)
{
    Stop(&slot->scrapeEmitter);
    Stop(&slot->surfaceEmitter);
    slot->speed = 0.0f;
    slot->isCounted = 0;
    if (--sounds->scrapeCount == 0)
        Stop(&sounds->objectSlideEmitter);
    --g_scrapeSoundCount;
}

// Starts the slot's scrape for the contact, unless something keeps it from sounding.
void StartScrape(CollisionSounds* sounds, CollisionScrapeSound* slot, const CollisionContact& contact, Entity* entity,
                 const uint32_t* workspace, const Vec4& soundPosition)
{
    const GameWorld* const world = entity->world;
    if (g_scrapeSoundCount >= kMaxScrapes || Game_IsLoading() || world->cutscenePlayer->current || IsRollPlaying(sounds))
        return;
    if (slot->soundEntry <= -1 || !SoundEntry(slot->soundEntry).scrapeCue)
        return;

    const SurfaceSound& row = SurfaceEntry(world, contact.otherSurface);
    slot->isCounted = 1;
    Play(workspace, &slot->scrapeEmitter, &SoundEntry(slot->soundEntry).scrapeCue, kCueLooping, soundPosition);
    SetSlider(slot->scrapeEmitter.emitter, "impact_surface_sharpness", row.sharpness);
    slot->surface = contact.otherSurface;
    if (row.scrapeCue)
        Play(workspace, &slot->surfaceEmitter, &row.scrapeCue, kCueLooping, soundPosition);
    if (Object* const part = PartOf(contact))
        SendPlayingChildImpactSound(part, &slot->scrapeEmitter);
    if (++sounds->scrapeCount == 1)
    {
        WorldMessagePlayObjectSliding message{};
        message.type = kObjMsgAvatarPlayObjectSliding;
        message.part = PartOf(contact);
        message.sound = &sounds->objectSlideEmitter;
        Send(entity, &message);
    }
    ++g_scrapeSoundCount;
}

// 0x822A7700. Gives the fastest sliding contacts a scrape sound each, one per g_physicsSounds entry.
void PhysicsAudio_UpdateScrape(CollisionSounds* sounds, const CollisionInfo* info, const CollisionContactRecord* begin,
                               const CollisionContactRecord* end, Entity* entity, const uint32_t* workspace,
                               bool silent, const Vec4& position, const Vec4& rotation, const Vec4& soundPosition)
{
    const CollisionContactRecord* best[kSlots] = {};
    float speeds[kSlots] = {}; // squared
    constexpr float kMinSpeedSquared = kMinScrapeSpeed * kMinScrapeSpeed;

    if (!silent)
    {
        for (const CollisionContactRecord* record = begin; record < end; ++record)
        {
            if (!(record->flags & 4) || (record->flags & 8))
                continue;
            const CollisionContact& contact = ContactOf(info, record);
            const Vec4 relative = Subtract(contact.velocity, contact.otherVelocity);
            if (!(Dot3(relative, relative) > kMinSpeedSquared))
                continue;
            const float along = 1.0f - std::fabs(Dot3(Vec3_Normalize(relative), contact.normal));
            const float speed = Dot3(relative, relative) * along * along;
            if (!(speed > kMinSpeedSquared))
                continue;
            const int32_t index =
                PhysicsAudio_FindSoundAtPoint(entity, sounds, PartOf(contact), position, rotation, contact.point);
            if (index <= -1)
                continue;

            if (!sounds->scrapes)
            {
                sounds->scrapes =
                    static_cast<CollisionScrapeSound*>(Mem_AllocZeroed(sizeof(CollisionScrapeSound) * kSlots));
                if (!sounds->scrapes)
                    return;
                for (int i = 0; i < kSlots; ++i)
                    sounds->scrapes[i].soundEntry = -1;
            }
            const CollisionScrapeSound* const slots = sounds->scrapes;
            if (std::any_of(slots, slots + sounds->slotCount,
                            [index](const CollisionScrapeSound& slot) { return slot.soundEntry == index; }))
                continue;
            for (int32_t i = 0; i < sounds->slotCount; ++i)
            {
                if (speed > speeds[i])
                {
                    best[i] = record;
                    speeds[i] = speed;
                    sounds->scrapes[i].soundEntry = index;
                    break;
                }
            }
        }
    }

    if (!sounds->scrapes)
        return;
    const GameWorld* const world = entity->world;
    for (int32_t i = 0; i < sounds->slotCount; ++i)
    {
        CollisionScrapeSound& slot = sounds->scrapes[i];
        slot.holdTime = silent ? 0.0f : CountDown(slot.holdTime, entity->frameTime);

        if (!best[i])
        {
            if (slot.holdTime == 0.0f && slot.isCounted)
                StopScrape(sounds, &slot);
            slot.soundEntry = -1;
            continue;
        }

        const CollisionContact& contact = ContactOf(info, best[i]);
        if (slot.holdTime == 0.0f)
        {
            slot.soundEntry = PhysicsAudio_FindSoundAtPoint(entity, sounds, PartOf(contact), position, rotation, contact.point);
            if (slot.isCounted)
            {
                slot.surface = 0;
                StopScrape(sounds, &slot);
            }
            StartScrape(sounds, &slot, contact, entity, workspace, soundPosition);
        }
        else if (slot.isCounted)
        {
            if (contact.otherSurface != slot.surface)
            {
                Stop(&slot.surfaceEmitter);
                slot.surface = contact.otherSurface;
                const SurfaceSound& row = SurfaceEntry(world, contact.otherSurface);
                if (HasSurface(contact) && row.scrapeCue)
                    Play(workspace, &slot.surfaceEmitter, &row.scrapeCue, kCueLooping, soundPosition);
                SetSlider(slot.scrapeEmitter.emitter, "impact_surface_sharpness", row.sharpness);
            }
            AudioEmitter_SetPosition(&slot.scrapeEmitter, &soundPosition);
            AudioEmitter_SetPosition(&slot.surfaceEmitter, &soundPosition);
        }

        slot.holdTime = kScrapeHold;
        // The range isn't squared on the Xbox either, though the speed is.
        const float target = Math_Remap(speeds[i], kMinScrapeSpeed, kMaxScrapeSpeed, 0.0f, 1.0f);
        const float step = entity->frameTime * kScrapeChangeRate;
        const float speed = target + std::min(std::max(slot.speed - target, -step), step);
        if (speed < slot.speed - kScrapeDeadBand || speed > slot.speed + kScrapeDeadBand)
        {
            SetSlider(slot.scrapeEmitter.emitter, "scrape_speed", speed * 100.0f);
            SetSlider(slot.surfaceEmitter.emitter, "scrape_speed", speed * 100.0f);
            if (AudioEmitter_IsPlaying(&sounds->objectSlideEmitter))
                SetSlider(sounds->objectSlideEmitter.emitter, "scrape_speed", speed * 100.0f);
            slot.speed = speed;
        }
    }
}

// Makes the rolling sound's block; null when there's no memory for it.
CollisionRollSound* MakeRollSound(CollisionSounds* sounds)
{
    if (!sounds->roll)
        sounds->roll = static_cast<CollisionRollSound*>(Mem_AllocZeroed(sizeof(CollisionRollSound)));
    return sounds->roll;
}

void ResetRollSound(CollisionRollSound* roll)
{
    roll->holdTime = 0.0f;
    roll->isPlaying = 0;
    roll->isCreak = 0;
    roll->contactSteps = 0;
    roll->soundEntry = -1;
    roll->groundSpin = Vec4{};
    roll->unk40 = Vec4{};
}

// 0x822A7FD0. The creak of an entity turning over with nothing touching it, if it answers with a cue.
void PhysicsAudio_UpdateCreak(CollisionSounds* sounds, const CollisionContactRecord* begin,
                              const CollisionContactRecord* end, Entity* entity, const uint32_t* workspace,
                              bool silent, const Vec4& position, const Vec4& angularVelocity)
{
    if (IsRollPlaying(sounds))
        return;

    bool touching = false;
    bool creaking = false;
    float spin = 0.0f;
    if (!silent)
    {
        touching = std::any_of(begin, end,
                               [](const CollisionContactRecord& record) { return (record.flags & 4) != 0; });
        spin = LargestAxis(angularVelocity);
        creaking = spin > kMinCreakSpin;
    }

    if (IsCreakPlaying(sounds))
    {
        CollisionRollSound* const roll = sounds->roll;
        if (!creaking)
            roll->amount -= entity->frameTime * kCreakFall;
        else if (touching)
            roll->amount -= entity->frameTime * kCreakFallTouching;
        else
            roll->amount = Math_Remap(spin, kMinCreakSpin, kMaxCreakSpin, 0.0f, 100.0f);
        SetSlider(roll->rollEmitter.emitter, "vehicle_creak_amount", roll->amount);
        if (roll->amount <= 0.0f)
        {
            Stop(&roll->rollEmitter);
            ResetRollSound(roll);
        }
        else
        {
            AudioEmitter_SetPosition(&roll->rollEmitter, &position);
        }
        return;
    }

    if (silent || !creaking || touching)
        return;
    WorldMessagePlayObjectToppling message{};
    message.type = kObjMsgAvatarPlayObjectToppling;
    Send(entity, &message);
    if (!message.creakCue || !*message.creakCue)
        return;
    CollisionRollSound* const roll = MakeRollSound(sounds);
    if (!roll)
        return;
    roll->isPlaying = 1;
    roll->isCreak = 1;
    Play(workspace, &roll->rollEmitter, message.creakCue, kCueLooping, position);
    roll->amount = Math_Remap(spin, kMinRollSpin, kMaxRollSpin, 0.0f, 100.0f);
    SetSlider(roll->rollEmitter.emitter, "vehicle_creak_amount", roll->amount);
    if (message.sliderName)
        SetSlider(roll->rollEmitter.emitter, message.sliderName, message.sliderSetting);
}

// Whether the body turns about an axis across the way it moves, by its spin in its own space.
bool IsRolling(const Vec4& rotation, const Vec4& velocity, const Vec4& spin)
{
    if (!(LargestAxis(spin) > kMinRollSpin) || !(Dot3(velocity, velocity) > 0.001f))
        return false;
    const Vec4 direction = Quat_InverseRotate(rotation, Vec3_Normalize(velocity));
    return std::fabs(Dot3(direction, Vec3_Normalize(spin))) < kMaxRollDot;
}

// 0x822A82C8. The sound of the entity rolling on what it touches, by its spin against that body's.
void PhysicsAudio_UpdateRoll(CollisionSounds* sounds, const CollisionInfo* info, const CollisionContactRecord* begin,
                             const CollisionContactRecord* end, Entity* entity, const uint32_t* workspace, bool silent,
                             const Vec4& position, const Vec4& rotation, const Vec4& soundPosition,
                             const Vec4& velocity, const Vec4& angularVelocity)
{
    if (IsCreakPlaying(sounds))
        return;

    CollisionRollSound* roll = sounds->roll;
    bool stopped = true;
    bool rolling = false;
    bool hasSurface = false;
    uint8_t surface = 0;
    float spin = 0.0f;
    const uint32_t* cue = nullptr;

    if (!silent && begin == end)
    {
        if (roll && roll->holdTime > 0.0f)
        {
            roll->holdTime = CountDown(roll->holdTime, entity->frameTime);
            stopped = roll->holdTime == 0.0f;
        }
    }
    else if (!silent)
    {
        const CollisionContactRecord* const record = std::find_if(
            begin, end, [](const CollisionContactRecord& candidate) { return !(candidate.flags & 8); });
        const CollisionContact* const contact = record != end ? &ContactOf(info, record) : nullptr;
        const int32_t index =
            contact ? PhysicsAudio_FindSoundAtPoint(entity, sounds, PartOf(*contact), position, rotation, contact->point) : -1;
        if (index > -1 && SoundEntry(index).rollCue)
        {
            cue = &SoundEntry(index).rollCue;
            roll = MakeRollSound(sounds);
            if (!roll)
                return;
            roll->soundEntry = index;
            roll->groundSpin = contact->otherInfo ? contact->otherInfo->angularVelocity : Vec4{};
            hasSurface = HasSurface(*contact);
            if (hasSurface)
                surface = contact->otherSurface;
            roll->holdTime = kRollHold;
            roll->contactSteps = std::min(roll->contactSteps + 1, kRollSteps + 1);
            stopped = false;
            const Vec4 local = Quat_InverseRotate(rotation, Subtract(angularVelocity, roll->groundSpin));
            spin = LargestAxis(local);
            rolling = IsRolling(rotation, velocity, local);
        }
    }
    if (!roll)
        return;

    if (roll->isPlaying)
    {
        if (rolling && !stopped)
            roll->amount = Math_Remap(spin, kMinRollSpin, kMaxRollSpin, 0.0f, 100.0f);
        else
            roll->amount -= entity->frameTime * kRollFall;
        if (roll->amount <= 0.0f)
        {
            Stop(&roll->rollEmitter);
            Stop(&roll->surfaceEmitter);
            ResetRollSound(roll);
            roll->surface = 0;
            return;
        }
        if (surface != roll->surface)
        {
            roll->surface = surface;
            Stop(&roll->surfaceEmitter);
            if (hasSurface && SurfaceEntry(entity->world, surface).scrapeCue)
                Play(workspace, &roll->surfaceEmitter, &SurfaceEntry(entity->world, surface).scrapeCue, kCueLooping,
                     soundPosition);
        }
        AudioEmitter_SetPosition(&roll->rollEmitter, &soundPosition);
        AudioEmitter_SetPosition(&roll->surfaceEmitter, &soundPosition);
        SetSlider(roll->rollEmitter.emitter, "roll_speed", roll->amount);
        SetSlider(roll->surfaceEmitter.emitter, "scrape_speed", roll->amount);
        return;
    }

    if (silent)
        return;
    if (!rolling)
    {
        roll->contactSteps = 0;
        return;
    }
    if (stopped || roll->contactSteps <= kRollSteps || roll->soundEntry == -1)
        return;
    roll->isCreak = 0;
    roll->contactSteps = 0;
    roll->isPlaying = 1;
    Play(workspace, &roll->rollEmitter, cue, kCueLooping, soundPosition);
    roll->amount = Math_Remap(spin, kMinRollSpin, kMaxRollSpin, 0.0f, 100.0f);
    SetSlider(roll->rollEmitter.emitter, "roll_speed", roll->amount);
    if (hasSurface)
    {
        roll->surface = surface;
        const SurfaceSound& row = SurfaceEntry(entity->world, surface);
        if (row.scrapeCue)
        {
            Play(workspace, &roll->surfaceEmitter, &row.scrapeCue, kCueLooping, soundPosition);
            SetSlider(roll->surfaceEmitter.emitter, "scrape_speed", roll->amount);
        }
    }
}

// 0x822A9488. Stops the slot's splash, or all of them for a slot past the last.
void PhysicsWaterAudio_StopSplash(CollisionSoundState* state, uint32_t slot)
{
    const uint32_t first = slot < kSlots ? slot : 0;
    const uint32_t last = slot < kSlots ? slot : kSlots - 1;
    for (uint32_t i = first; i <= last; ++i)
    {
        if (state->areSplashesPlaying[i] && AudioEmitter_IsPlaying(&state->splashEmitters[i]))
        {
            Stop(&state->splashEmitters[i]);
            state->splashSizes[i] = 0.0f;
            state->areSplashesPlaying[i] = 0;
        }
    }
    if (slot >= kSlots || static_cast<int32_t>(slot) == state->growingSplash)
    {
        state->splashGrowTime = 0.0f;
        state->growingSplash = -1;
    }
}

// 0x822A8DC8. Grows the splash just started, or plays the cue in a free slot or that of the smallest splash.
int32_t PhysicsWaterAudio_PlaySplash(CollisionSoundState* state, int32_t slots, const uint32_t* cue,
                                     const uint32_t* workspace, float size, const Vec4& position)
{
    if (state->growingSplash != -1 && state->splashGrowTime > 0.0f)
    {
        const int32_t current = state->growingSplash;
        if (size > state->splashSizes[current])
        {
            SetSlider(state->splashEmitters[current].emitter, "water_engine_splash_size", size * 100.0f);
            state->splashSizes[current] = size;
        }
        state->splashGrowTime = kSplashGrowTime;
        return current;
    }

    int32_t slot = -1;
    int32_t least = 1; // whole on the Xbox too, so only a slot under 1 can be taken over
    bool replace = false;
    int32_t i = 0;
    for (; i < slots; ++i)
    {
        if (!state->areSplashesPlaying[i] && !AudioEmitter_IsPlaying(&state->splashEmitters[i]))
        {
            slot = i;
            least = 0;
            replace = false;
            break;
        }
        if (state->splashSizes[i] < static_cast<float>(least))
        {
            least = static_cast<int32_t>(state->splashSizes[i]);
            slot = i;
            replace = true;
        }
    }
    if (slot == -1 || !(static_cast<float>(least) < size))
        return -1;
    if (replace)
        PhysicsWaterAudio_StopSplash(state, static_cast<uint32_t>(slot));
    if (!cue)
        return -1;

    AudioEmitterHandle* const sound = &state->splashEmitters[slot];
    Play(workspace, sound, cue, kCueOnce, position);
    // The Xbox marks the slot its search ended on, not the one taken over; past the last that word is growingSplash.
    if (i < kSlots)
        state->areSplashesPlaying[i] = 1;
    else
        state->growingSplash = 1;
    if (!AudioEmitter_IsPlaying(sound))
        return -1;
    SetSlider(sound->emitter, "water_engine_splash_size", size * 100.0f);
    state->splashSizes[slot] = std::max(size, 1.0f);
    state->growingSplash = slot;
    state->splashGrowTime = kSplashGrowTime;
    return slot;
}

// 0x822A9010. Starts the spray if there's a cue for it, and raises it to the amount.
void PhysicsWaterAudio_RaiseSpray(CollisionSoundState* state, const uint32_t* cue, const uint32_t* workspace,
                                  float amount, const Vec4& position)
{
    if (!state->isSprayPlaying && !AudioEmitter_IsPlaying(&state->sprayEmitter) && cue)
    {
        Play(workspace, &state->sprayEmitter, cue, kCueLooping, position);
        state->isSprayPlaying = 1;
    }
    if (state->sprayAmount < amount)
    {
        state->sprayAmount = amount;
        if (state->isSprayPlaying && AudioEmitter_IsPlaying(&state->sprayEmitter))
            SetSlider(state->sprayEmitter.emitter, "water_spray_amount", amount * 100.0f);
    }
}

// 0x822A90F8. Moves the wake along and gives it the body's speed, smoothed.
void PhysicsWaterAudio_UpdateEngineSpeed(CollisionSoundState* state, float dt, const Vec4& position,
                                         const Vec4& velocity)
{
    if (!state->isWakePlaying || !AudioEmitter_IsPlaying(&state->wakeEmitter))
        return;
    AudioEmitter_SetPosition(&state->wakeEmitter, &position);
    const float speed = Math_Remap(std::sqrt(Dot3(velocity, velocity)), 0.0f, 40.0f, 0.0f, 100.0f);
    state->engineSpeed = state->engineSpeed < 0.0f
                             ? speed
                             : state->engineSpeed + (speed - state->engineSpeed) * Frame_ShareOver(0.2f, dt);
    SetSlider(state->wakeEmitter.emitter, "water_engine_speed", state->engineSpeed);
}

// 0x822A9228. Runs the splashes down and frees those that finished.
void PhysicsWaterAudio_UpdateSplashes(CollisionSoundState* state, float dt, bool silent)
{
    for (int i = 0; i < kSlots; ++i)
    {
        if (state->areSplashesPlaying[i] && (silent || !AudioEmitter_IsPlaying(&state->splashEmitters[i])))
        {
            Stop(&state->splashEmitters[i]);
            state->areSplashesPlaying[i] = 0;
        }
        if (state->splashSizes[i] > 0.0f)
            state->splashSizes[i] -= dt * kSplashDecay;
    }
    if (state->splashGrowTime > 0.0f)
    {
        if (state->splashGrowTime <= dt)
        {
            state->splashGrowTime = 0.0f;
            state->growingSplash = -1;
        }
        else
        {
            state->splashGrowTime -= dt;
        }
    }
}

// 0x822A9308. Lets the spray die down, and stops it at nothing or when silent.
void PhysicsWaterAudio_DecaySpray(CollisionSoundState* state, float dt, bool silent, const Vec4& position)
{
    bool stop = silent;
    if (state->sprayAmount > 0.0f)
    {
        state->sprayAmount -= dt * kSprayDecay;
        if (state->sprayAmount <= 0.0f)
        {
            stop = true;
        }
        else if (state->isSprayPlaying && AudioEmitter_IsPlaying(&state->sprayEmitter))
        {
            AudioEmitter_SetPosition(&state->sprayEmitter, &position);
            SetSlider(state->sprayEmitter.emitter, "water_spray_amount", state->sprayAmount * 100.0f);
        }
    }
    if (stop && state->isSprayPlaying)
    {
        if (AudioEmitter_IsPlaying(&state->sprayEmitter))
            Stop(&state->sprayEmitter);
        state->sprayAmount = 0.0f;
        state->isSprayPlaying = 0;
    }
}

// 0x822A9410. Stops the wake.
void PhysicsWaterAudio_StopEngine(CollisionSoundState* state)
{
    if (!state->isWakePlaying)
        return;
    if (AudioEmitter_IsPlaying(&state->wakeEmitter))
        Stop(&state->wakeEmitter);
    state->isWakePlaying = 0;
    state->engineSpeed = -1.0f;
}

// Starts or stops a heavy body's wake. The Xbox has speeds and a cue for a light one too, but only gets here heavy.
void UpdateWake(CollisionSoundState* state, const uint32_t* workspace, const Vec4& position, const Vec4& velocity)
{
    if (state->wetness == 1.0f)
    {
        const float speed = std::sqrt(Dot3(velocity, velocity));
        const uint32_t* const cue = WaterCue(kWaterCueHeavyWake);
        if (speed > kHeavyWakeStart)
        {
            if (!state->isWakePlaying && !AudioEmitter_IsPlaying(&state->wakeEmitter) && cue)
            {
                Play(workspace, &state->wakeEmitter, cue, kCueLooping, position);
                state->isWakePlaying = 1;
            }
        }
        else if (speed < kHeavyWakeStop)
        {
            PhysicsWaterAudio_StopEngine(state);
        }
    }
    else if (state->wetness == 0.0f)
    {
        PhysicsWaterAudio_StopEngine(state);
    }
}

// How big a splash the body makes this step, or 0. A light one splashes by how long it was out of the water, a heavy
// one by how fast it goes under.
float SplashAmount(CollisionSounds* sounds, CollisionSoundState* state, const PhysicsWaterState& water, float rise,
                   float dt)
{
    if (water.size < kHeavyInWater)
    {
        if (water.isInWater)
        {
            state->entrySplash = sounds->timeOutOfWater * 20.0f;
            sounds->timeOutOfWater = 0.0f;
        }
        else
        {
            sounds->timeOutOfWater += dt;
            state->entrySplash = 0.0f;
        }
        if (state->entrySplash <= 5.0f)
            return 0.0f;
        return Math_Remap(state->entrySplash, 2.0f, 20.0f, kLightSplashLow, kLightSplashHigh);
    }
    const float min = kMinHeavySplash * water.size;
    if (!(rise > min))
        return 0.0f;
    return Math_Remap(rise, min, kMaxHeavySplash * water.size, kHeavySplashLow, kHeavySplashHigh);
}

// 0x822A8A38. The splashes, spray and wake of a body in water.
void PhysicsAudio_UpdateWater(CollisionSounds* sounds, const PhysicsWaterState& water, const Entity* entity,
                              const uint32_t* workspace, bool silent, const Vec4& position, const Vec4& velocity)
{
    const float dt = entity->frameTime;
    if (!water.hasBuoyancyAction || !(dt > 0.0f))
        return;
    CollisionSoundState* state = sounds->water;
    if (!state)
    {
        if (!water.isInWater)
        {
            sounds->timeOutOfWater += dt;
            return;
        }
        state = static_cast<CollisionSoundState*>(Mem_AllocZeroed(sizeof(CollisionSoundState)));
        sounds->water = state;
        if (!state)
            return;
    }

    const float rise = (water.submergedAmount - state->lastSubmergedVolume) / dt;
    state->lastSubmergedVolume = water.submergedAmount;
    state->wetness = water.isInWater ? 1.0f : CountDown(state->wetness, dt);

    const bool heavy = water.size >= kHeavyInWater;
    if (silent || !heavy)
        PhysicsWaterAudio_StopEngine(state);
    else
        UpdateWake(state, workspace, position, velocity);
    if (!silent)
    {
        const float amount = SplashAmount(sounds, state, water, rise, dt);
        if (amount > 0.0f)
        {
            PhysicsWaterAudio_PlaySplash(state, sounds->slotCount,
                                         WaterCue(heavy ? kWaterCueHeavySplash : kWaterCueLightSplash), workspace,
                                         amount, position);
            PhysicsWaterAudio_RaiseSpray(state, heavy ? WaterCue(kWaterCueSpray) : nullptr, workspace, amount,
                                         position);
        }
    }

    PhysicsWaterAudio_UpdateEngineSpeed(state, dt, position, velocity);
    PhysicsWaterAudio_DecaySpray(state, dt, silent, position);
    PhysicsWaterAudio_UpdateSplashes(state, dt, silent);
    state->wasInWater = water.isInWater;
}

// The impulse a contact must reach to sound: more while rolling, and more than the weakest slot when all are taken.
float MinImpact(const CollisionSounds* sounds)
{
    const float min = IsRollPlaying(sounds) ? kMinImpactRolling : kMinImpact;
    if (!sounds->impacts)
        return min;
    float weakest = FLT_MAX;
    for (int32_t i = 0; i < sounds->slotCount; ++i)
    {
        if (sounds->impacts[i].impulse == 0.0f)
            return min;
        weakest = std::min(weakest, sounds->impacts[i].impulse);
    }
    return weakest;
}
} // namespace

// 0x821C4550
int32_t PhysicsAudio_FindSoundAtPoint(Entity* entity, const CollisionSounds* sounds, Object* part, const Vec4& position,
                           const Vec4& rotation, const Vec4& point)
{
    if (sounds->soundEntry == kCollisionSoundFindByMessage)
    {
        WorldMessageFindCollisionId message{};
        message.type = kObjMsgAvatarFindCollisionId;
        message.part = part;
        message.soundIndex = -1;
        message.position = point;
        Send(entity, &message);
        return message.soundIndex;
    }
    if (sounds->secondSoundEntry > -1)
    {
        const PhysicsSound& entry = SoundEntry(sounds->soundEntry);
        const Vec4 local = Quat_InverseRotate(rotation, Subtract(point, position));
        if (local.x > entry.boxMin[0] && local.y > entry.boxMin[1] && local.z > entry.boxMin[2] &&
            entry.boxMax[0] > local.x && entry.boxMax[1] > local.y && entry.boxMax[2] > local.z)
            return sounds->secondSoundEntry;
    }
    return sounds->soundEntry;
}

// 0x822A6C38
bool CollisionSounds_IsSilenced(const CollisionSounds* sounds, const Entity* entity)
{
    return sounds->silenceCount > 0 || Game_IsLoading() || entity->world->cutscenePlayer->current || sounds->silentTime > 0.0f;
}

// 0x822A66B0
void CollisionSounds_StartConstantSound(CollisionSounds* sounds, GameWorld* world, int32_t slots, const Vec4& position)
{
    if (!sounds)
        return;
    if (sounds->soundEntry > -1 && SoundEntry(sounds->soundEntry).loopCue)
        Play(&world->audioWorkspace, &sounds->constantEmitter, &SoundEntry(sounds->soundEntry).loopCue, kCueLooping, position);
    sounds->slotCount = slots;
}

// 0x822A6750
void PhysicsAudio_Update(CollisionSounds* sounds, CollisionInfo* info, Entity* entity, const PhysicsWaterState* water,
                         const CollisionContactRecord* begin, const CollisionContactRecord* end, bool silent,
                         const Vec4& position, const Vec4& rotation, const Vec4& velocity,
                         const Vec4& angularVelocity, const Vec4& soundPosition)
{
    const uint32_t* const workspace = &entity->world->audioWorkspace;
    if (sounds->silentTime != 0.0f)
        sounds->silentTime = CountDown(sounds->silentTime, entity->frameTime);
    if (CollisionSounds_IsSilenced(sounds, entity))
        silent = true;
    if (sounds->impacts)
        PhysicsAudio_UpdateImpactVoices(sounds, position, rotation);

    const bool onlyImpacts = silent || sounds->holdCount;
    PhysicsAudio_UpdateCreak(sounds, begin, end, entity, workspace, onlyImpacts, soundPosition, angularVelocity);
    PhysicsAudio_UpdateRoll(sounds, info, begin, end, entity, workspace, onlyImpacts, position, rotation,
                            soundPosition, velocity, angularVelocity);
    PhysicsAudio_UpdateScrape(sounds, info, begin, end, entity, workspace, onlyImpacts, position, rotation,
                              soundPosition);
    PhysicsAudio_UpdateWater(sounds, *water, entity, workspace, onlyImpacts, soundPosition, velocity);

    if (!silent)
    {
        const float min = MinImpact(sounds);
        for (const CollisionContactRecord* record = begin; record < end && g_impactSoundCount < kMaxImpacts; ++record)
        {
            if (!(record->flags & 4) &&
                PhysicsAudio_TryPlayContactImpact(sounds, info, entity, record, min, position, rotation))
                break;
        }
    }

    if (AudioEmitter_IsPlaying(&sounds->constantEmitter))
    {
        if (silent)
        {
            Audio_SetSoundVolume(sounds->constantEmitter.emitter, 0.0f);
        }
        else
        {
            Audio_SetSoundVolume(sounds->constantEmitter.emitter, 1.0f);
            AudioEmitter_SetPosition(&sounds->constantEmitter, &position);
        }
    }
    sounds->maySound = !silent;
}

// 0x822A6A88
void PhysicsObject_TryPlayImpactAudio(Entity* entity, float force, const uint32_t* cue, const Vec4& point)
{
    CollisionSounds* const sounds = &entity->collisionInfo.sounds;
    if (!sounds->maySound || CollisionSounds_IsSilenced(sounds, entity) || !(force > 0.0f) || g_impactSoundCount >= kMaxImpacts)
        return;
    PhysicsAudio_PlayImpact(sounds, entity, force, -1.0f, -1, cue, nullptr, 0, true, nullptr, nullptr, nullptr,
                            entity->position, entity->rotation, point);
}

// 0x822A6B48
void PhysicsObject_PlayWaterSplashAudio(Entity* entity, float size, const Vec4& position)
{
    CollisionSounds* const sounds = &entity->collisionInfo.sounds;
    if (!sounds->maySound || CollisionSounds_IsSilenced(sounds, entity))
        return;
    if (!sounds->water)
    {
        sounds->water = static_cast<CollisionSoundState*>(Mem_AllocZeroed(sizeof(CollisionSoundState)));
        if (!sounds->water)
            return;
    }
    PhysicsWaterAudio_PlaySplash(sounds->water, sounds->slotCount,
                                 WaterCue(size < 0.5f ? kWaterCueLightSplash : kWaterCueHeavySplash),
                                 &entity->world->audioWorkspace, size, position);
}
