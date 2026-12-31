#include "game/collision_info.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>

#include "core/frame_timer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/multiplayer.h"
#include "game/physics_sounds.h"
#include "game/vehicle_block_messages.h"
#include "game/world_part_fe8.h"
#include "game/world_query.h"
#include "libraries/havok.h"

int32_t g_impactEffectCount;        // the impact effects alive
int32_t g_scrapeEffectCount;        // the scrape effects alive
int32_t g_removingCollisionEffects; // set while CollisionEffects_RemoveAll removes effects
int32_t g_impactSoundCount;         // 0x82E18270, the impact sounds playing
int32_t g_scrapeSoundCount;         // 0x82E18274, the scrape sounds playing

namespace
{
constexpr float kSoundUnk5C = 0.5f;    // flt_82D9E298, only ever read
constexpr float kAttachedHold = 0.8f;  // 0x3F4CCCCD
constexpr int kImpactSounds = 3;
constexpr int kScrapeSounds = 3;
constexpr int kImpactEffects = 10;
constexpr int kScrapeEffects = 5;

const PhysicsSound* PhysicsSounds()
{
    return reinterpret_cast<const PhysicsSound*>(g_physicsSounds);
}

// The entry named so, case ignored, or -1; also for an empty name.
int32_t FindPhysicsSound(const char* name)
{
    if (!*name || g_physicsSoundCount == 0)
        return -1;
    for (uint32_t i = 0; i < g_physicsSoundCount; ++i)
    {
        if (!String_CompareNoCase(name, PhysicsSounds()[i].name))
            return static_cast<int32_t>(i);
    }
    return -1;
}

void ResetHandle(AudioEmitterHandle* handle)
{
    handle->emitter = nullptr;
    handle->workspace = 0xFFFFFFFFu;
    handle->source = -1;
}

void StopSound(AudioEmitterHandle* handle)
{
    AudioEmitter_Release(handle, true, 0);
}

// Empties an inline array without freeing it.
void Clear(InlineArray* array)
{
    array->count = 0;
    array->end = array->data;
}

// Removes the contact and its record at the same index of records.
void RemoveContact(CollisionInfo* info, CollisionContact* contact)
{
    const ptrdiff_t index = (reinterpret_cast<uint8_t*>(contact) - info->contacts.data) / info->contacts.elementSize;
    InlineArray_RemoveUnordered(&info->records, info->records.data + index * info->records.elementSize);
    InlineArray_RemoveUnordered(&info->contacts, contact);
}

// Removes the records whose otherBody is the body.
template <typename Record>
void RemoveRecordsWith(InlineArray* array, const void* body)
{
    Record* end = InlineArray_End<Record>(*array);
    for (Record* record = InlineArray_Begin<Record>(*array); record < end; ++record)
    {
        if (record->otherBody == body)
        {
            InlineArray_RemoveUnordered(array, record);
            --record;
            --end;
        }
    }
}

void RemoveEffect(GameWorld* world, Effect*& effect, int32_t& alive)
{
    if (!effect)
        return;
    EffectManager_RemoveEffect(world->effectManager, effect);
    --alive;
    effect = nullptr;
}

// The game's inlined random number: an LCG step, its low 23 bits as a float in [0, 1).
float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
}

// Sets one of the script's recordsEffectsAndDecals while it keeps handles; the splashes clear one around what they
// spawn.
void SetScriptFlag(int index, uint8_t value)
{
    LevelScript* const script = Level_CurrentScript();
    if (script && script->keepsHandles && !script->isReplay)
        script->recordsEffectsAndDecals[index] = value;
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float Length3(const Vec4& v)
{
    return std::sqrt(Dot3(v, v));
}

// How far the point is from the line through the start along the edge, the edge's length given.
float DistanceToLine(const Vec4& start, const Vec4& edge, float length, const Vec4& point)
{
    const Vec4 d = Sub(start, point);
    const Vec4 cross{edge.y * d.z - edge.z * d.y, edge.z * d.x - edge.x * d.z, edge.x * d.y - edge.y * d.x, 0.0f};
    return Length3(cross) * (1.0f / length);
}

// A splash and a ripple at the point, both scaled by the strength; the splashes point away from below the origin.
void Splash(CollisionSplashState* target, GameWorld* world, const CollisionSplashPoint& point, const Vec4& edge,
            float strength, const Vec4& force, const Vec4& origin)
{
    constexpr float kRise = 4.0f;         // flt_821089D8
    constexpr float kRippleRadius = 1.2f; // flt_8210389C
    Vec4 away = Sub(point.position, origin);
    away.y += kRise;
    // The Xbox scales by an unrefined reciprocal square root estimate.
    const float scale = 1.0f / Length3(away);
    away = Vec4{away.x * scale, away.y * scale, away.z * scale, away.w * scale};
    const float splash = RandomUnit() * 2.5f + 3.5f;
    World_SpawnEdgeSplash(world, point.radius, splash * strength, point.position, edge, force, away);
    const float ripple = RandomUnit() * 0.5f + 1.5f;
    CollisionSplashState_AddRipple(target, world, point.radius * kRippleRadius, ripple * strength,
                                           point.position);
}
} // namespace

// 0x822A0BC0. Names the physics sound (or "findbymsg") and the impact effect (likewise) from the world's table;
// the Xbox's r6 is unused.
void CollisionInfo_Init(CollisionInfo* info, const char* sound, const char* effect, float damageScale,
                        GameWorld* world)
{
    constexpr int32_t kDefaultImpactEffects = 1;
    constexpr int32_t kDefaultScrapeEffects = 2;
    InlineArray_Init(&info->records, sizeof(CollisionContactRecord), 0, 0);
    InlineArray_Init(&info->contacts, sizeof(CollisionContact), 0, 0);
    info->flags |= 4 | 8;
    if (sound)
    {
        int32_t index = kCollisionSoundFindByMessage;
        bool found = true;
        if (!String_CompareNoCase(sound, "findbymsg"))
        {
            info->flags |= 0x10;
        }
        else
        {
            index = vehicleBlock_FindIndexByName(sound);
            found = index != -1;
            if (found)
            {
                const PhysicsSound& entry = PhysicsSounds()[index];
                info->surface = static_cast<uint8_t>(entry.surfaceType);
                info->surfaceFlags = entry.surfaceFlags;
            }
        }
        if (found)
        {
            CollisionSounds& sounds = info->sounds;
            info->flags |= 1 | 2;
            sounds.soundEntry = index;
            sounds.secondSoundEntry = index <= -1 ? -1 : PhysicsSound_FindBoxSound(index);
            ResetHandle(&sounds.constantEmitter);
            ResetHandle(&sounds.objectImpactEmitter);
            sounds.timeOutOfWater = 0.0f;
            sounds.unk5C = kSoundUnk5C;
            if (sounds.secondSoundEntry > -1)
                info->flags |= 0x10;
            info->effects.impactSlotCount = kDefaultImpactEffects;
            info->effects.scrapeSlotCount = kDefaultScrapeEffects;
        }
    }
    info->effectRow = -1;
    if (effect)
    {
        if (!String_CompareNoCase(effect, "findbymsg"))
            info->effectRow = kCollisionEffectFindByMessage;
        else
            info->effectRow = CollisionDamageTable_FindRow(&world->collisionEffects, effect);
    }
    if (info->effectRow == -1)
        info->effectRow = 0;
    info->damageScale = damageScale;
}

// 0x822A0D78
void CollisionInfo_Free(CollisionInfo* info)
{
    CollisionEffects& effects = info->effects;
    CollisionSounds& sounds = info->sounds;
    for (void** block : {reinterpret_cast<void**>(&effects.impacts), reinterpret_cast<void**>(&effects.scrapes),
                         reinterpret_cast<void**>(&effects.roll), reinterpret_cast<void**>(&sounds.impacts),
                         reinterpret_cast<void**>(&sounds.scrapes), reinterpret_cast<void**>(&sounds.roll),
                         reinterpret_cast<void**>(&sounds.water)})
    {
        if (*block)
        {
            Mem_Free(*block);
            *block = nullptr;
        }
    }
    InlineArray_Free(&info->records);
    InlineArray_Free(&info->contacts);
}

// 0x822A1008
void CollisionInfo_DetachFromBody(CollisionInfo* info, void* body, GameWorld* world)
{
    if (body)
    {
        if (CollisionInfoListener* const listener = info->listener)
        {
            listener->fixedPointCount = 0;
            listener->pointCount = 0;
            listener->isWorkerPendingConfirmed = 0;
            listener->workerPending.otherBody = nullptr;
            listener->isMainPendingConfirmed = 0;
            listener->mainPending.otherBody = nullptr;
            Clear(&listener->workerImpacts);
            Clear(&listener->mainImpacts);
            Clear(&listener->workerContacts);
            Clear(&listener->mainContacts);
            hkpEntity_RemoveCollisionListener(body, listener);
            if (info->listener)
                info->listener->Destroy(1);
            info->listener = nullptr;
        }
        HavokEntity_CompactCollisionListeners(body);
    }
    Clear(&info->contacts);
    Clear(&info->records);
    if (info->flags & 1)
        CollisionSounds_Reset(&info->sounds);
    if (info->flags & 2)
        CollisionEffects_RemoveAll(&info->effects, world);
}

// 0x822A1108
void CollisionInfo_RemoveContactsWith(CollisionInfo* info, void* other, void* body)
{
    if (!other || other == body)
    {
        Clear(&info->contacts);
        Clear(&info->records);
    }
    if (info->listener)
        CollisionInfoListener_RemoveRecordsForBody(info->listener, other);
    CollisionContact* end = InlineArray_End<CollisionContact>(info->contacts);
    for (CollisionContact* contact = InlineArray_Begin<CollisionContact>(info->contacts); contact < end; ++contact)
    {
        if (contact->otherBody && contact->otherBody == other)
        {
            RemoveContact(info, contact);
            --contact;
            --end;
        }
    }
}

// 0x822A2038. Forgets the body's records, or every record without one.
void CollisionInfoListener_RemoveRecordsForBody(CollisionInfoListener* listener, void* body)
{
    if (!body)
    {
        listener->isWorkerPendingConfirmed = 0;
        listener->workerPending.otherBody = nullptr;
        listener->isMainPendingConfirmed = 0;
        listener->mainPending.otherBody = nullptr;
        Clear(&listener->workerImpacts);
        Clear(&listener->mainImpacts);
        Clear(&listener->workerContacts);
        Clear(&listener->mainContacts);
        return;
    }
    if (listener->workerPending.otherBody && listener->workerPending.otherBody == body)
    {
        listener->isWorkerPendingConfirmed = 0;
        listener->workerPending.otherBody = nullptr;
    }
    if (listener->mainPending.otherBody && listener->mainPending.otherBody == body)
    {
        listener->isMainPendingConfirmed = 0;
        listener->mainPending.otherBody = nullptr;
    }
    RemoveRecordsWith<ListenerImpactRecord>(&listener->workerImpacts, body);
    RemoveRecordsWith<ListenerImpactRecord>(&listener->mainImpacts, body);
    RemoveRecordsWith<ListenerContactRecord>(&listener->workerContacts, body);
    RemoveRecordsWith<ListenerContactRecord>(&listener->mainContacts, body);
}

// 0x82211560. Stops every sound and frees its slots for reuse.
void CollisionSounds_Reset(CollisionSounds* sounds)
{
    sounds->scrapeCount = 0;
    StopSound(&sounds->objectSlideEmitter);
    if (sounds->impacts)
    {
        for (int i = 0; i < kImpactSounds; ++i)
        {
            CollisionImpactSound& slot = sounds->impacts[i];
            if (slot.impulse != 0.0f)
                --g_impactSoundCount;
            StopSound(&slot.impactEmitter);
            StopSound(&slot.objectEmitter);
            StopSound(&slot.surfaceEmitter);
            slot.impulse = 0.0f;
            slot.soundEntry = -1;
        }
    }
    if (sounds->scrapes)
    {
        for (int i = 0; i < kScrapeSounds; ++i)
        {
            CollisionScrapeSound& slot = sounds->scrapes[i];
            if (slot.isCounted)
                --g_scrapeSoundCount;
            StopSound(&slot.scrapeEmitter);
            StopSound(&slot.surfaceEmitter);
            slot.soundEntry = -1;
            slot.holdTime = 0.0f;
            slot.speed = 0.0f;
            slot.isCounted = 0;
            slot.surface = 0;
        }
    }
    sounds->maySound = 0;
    StopSound(&sounds->constantEmitter);
    StopSound(&sounds->objectImpactEmitter);
    sounds->objectPlayedImpact = 0;
    if (CollisionRollSound* const roll = sounds->roll)
    {
        StopSound(&roll->rollEmitter);
        StopSound(&roll->surfaceEmitter);
        roll->holdTime = 0.0f;
        roll->surface = 0;
        roll->amount = 0.0f;
        roll->isPlaying = 0;
        roll->isCreak = 0;
        roll->groundSpin = Vec4{}; // v45|v77, taken as v77
        roll->contactSteps = 0;
        roll->unk40 = Vec4{};
        roll->soundEntry = -1;
    }
    sounds->timeOutOfWater = 0.0f;
    if (CollisionSoundState* const state = sounds->water)
    {
        state->wetness = 0.0f;
        state->lastSubmergedVolume = 0.0f;
        state->wasInWater = 0;
        state->entrySplash = 0.0f;
        for (int i = 0; i < 3; ++i)
        {
            state->splashSizes[i] = 0.0f;
            ResetHandle(&state->splashEmitters[i]);
            state->areSplashesPlaying[i] = 0;
        }
        state->splashGrowTime = 0.0f;
        state->growingSplash = -1;
        state->sprayAmount = 0.0f;
        StopSound(&state->sprayEmitter);
        state->engineSpeed = 0.0f;
        state->isSprayPlaying = 0;
        StopSound(&state->wakeEmitter);
        state->isWakePlaying = 0;
    }
    sounds->playsWithoutSlots = 0;
    sounds->unk5C = kSoundUnk5C;
}

// 0x822A26A0. Removes every impact, scrape and roll effect from the world's effect manager.
void CollisionEffects_RemoveAll(CollisionEffects* effects, GameWorld* world)
{
    g_removingCollisionEffects = 1;
    if (effects->impacts)
    {
        for (int i = 0; i < kImpactEffects; ++i)
        {
            RemoveEffect(world, effects->impacts[i].ownEffect, g_impactEffectCount);
            RemoveEffect(world, effects->impacts[i].otherEffect, g_impactEffectCount);
        }
    }
    if (effects->scrapes)
    {
        for (int i = 0; i < kScrapeEffects; ++i)
        {
            CollisionScrapeEffect& slot = effects->scrapes[i];
            RemoveEffect(world, slot.ownEffect, g_scrapeEffectCount);
            RemoveEffect(world, slot.otherEffect, g_scrapeEffectCount);
            slot.slideTime = 0.0f;
            slot.isUsed = 0;
        }
    }
    g_removingCollisionEffects = 0;
    if (CollisionRollEffect* const roll = effects->roll)
    {
        if (roll->effect)
        {
            EffectManager_RemoveEffect(world->effectManager, roll->effect);
            roll->effect = nullptr;
        }
        roll->isUsed = 0;
        roll->timeLeft = 0.0f;
    }
}

// 0x82350998
int32_t vehicleBlock_FindIndexByName(const char* name)
{
    return FindPhysicsSound(name);
}

// 0x82350A20. The entry the indexed entry's boxSoundName names, when its hasBoxSound is set.
int32_t PhysicsSound_FindBoxSound(int32_t index)
{
    const PhysicsSound& entry = PhysicsSounds()[index];
    if (!entry.hasBoxSound)
        return -1;
    return FindPhysicsSound(entry.boxSoundName);
}

// 0x82384E78. The table's header counts its rows and names; the names follow the rows.
int32_t CollisionDamageTable_FindRow(const void* const* table, const char* name)
{
    constexpr uint32_t kNameSize = 64;
    const auto* const header = static_cast<const uint32_t*>(*table);
    const uint32_t rows = header[0];
    const uint32_t count = header[1];
    const char* entry = static_cast<const char*>(*table) + 20 + rows * 8 * (count + 8);
    for (uint32_t i = 0; i < count; ++i, entry += kNameSize)
    {
        if (!std::strcmp(entry, name))
            return static_cast<int32_t>(i);
    }
    return -1;
}

// 0x822A4320. The box runs from low to high, turned by the rotation about the origin. Points near its bottom edges
// along x splash by how far x lies across the force; within half that of the ones along z, by z's.
void CollisionSplashState_SplashAlongBoxEdges(CollisionSplashState* target, const CollisionSplashPoint* points, int32_t count,
                                     GameWorld* world, float scale, const Vec4& origin, const Vec4& rotation,
                                     const Vec4& force, const Vec4& low, const Vec4& high)
{
    constexpr float kMinStrength = 0.0001f; // flt_82100058
    constexpr float kReach = 8.0f;          // flt_820FED64
    constexpr uint16_t kNeeded = 2 | 8;
    const auto corner = [&](float x, float y, float z) {
        const Vec4 turned = Quat_Rotate(rotation, Vec4{x, y, z, 0.0f});
        return Vec4{turned.x + origin.x, turned.y + origin.y, turned.z + origin.z, turned.w + origin.w};
    };
    const Vec4 base = corner(low.x, low.y, low.z);
    const Vec4 alongZ = corner(low.x, low.y, high.z);
    const Vec4 alongX = corner(high.x, low.y, low.z);
    const Vec4 edgeZ = Sub(alongZ, base);
    const Vec4 edgeX = Sub(alongX, base);
    // Across the force, flat: up crossed with it.
    const Vec4 side = Vec3_Normalize(Vec4{force.z, 0.0f, -force.x, 0.0f});
    const float lengthX = Length3(edgeX);
    const float lengthZ = Length3(edgeZ);
    const Vec4 directionX = Vec3_Normalize(edgeX);
    const Vec4 directionZ = Vec3_Normalize(edgeZ);
    const float strengthX = std::fabs(Dot3(directionX, side)) * scale;
    const float strengthZ = std::fabs(Dot3(directionZ, side)) * scale;

    for (int32_t i = 0; i < count; ++i)
    {
        const CollisionSplashPoint& point = points[i];
        if ((point.flags & kNeeded) != kNeeded)
            continue;
        const float reach = point.radius * kReach;
        if (strengthX > kMinStrength && lengthX > 0.0f &&
            (DistanceToLine(base, edgeX, lengthX, point.position) <= reach ||
             DistanceToLine(alongZ, edgeX, lengthX, point.position) <= reach))
            Splash(target, world, point, directionX, strengthX, force, origin);
        const float halfReach = reach * 0.5f;
        if (strengthZ > kMinStrength && lengthZ > 0.0f &&
            (DistanceToLine(base, edgeZ, lengthZ, point.position) <= halfReach ||
             DistanceToLine(alongX, edgeZ, lengthZ, point.position) <= halfReach))
            Splash(target, world, point, directionZ, strengthZ, force, origin);
    }
}

// 0x822A4FD8. With a chance of the strength squared, two splash effects at a random place along the edge within the
// radius, a tenth either way across, pointing along the direction; each is handed the force.
void World_SpawnEdgeSplash(GameWorld* world, float radius, float strength,
                                            const Vec4& point, const Vec4& edge, const Vec4& force,
                                            const Vec4& direction)
{
    constexpr float kStrong = 0.3f;    // flt_821003F8
    constexpr float kDuration = 0.5f;  // flt_82000B88
    constexpr int32_t kForceParam = 12;
    const ImpactEffectSettings* const assets = world->physics.impactSettings;
    if (RandomUnit() > std::min(strength * strength, 1.0f) * (g_frameTime * kXboxFrameRate))
        return;
    const float along = (radius + radius) * RandomUnit() - radius;
    const float z = RandomUnit() * 0.2f - 0.1f;
    const float x = RandomUnit() * 0.2f - 0.1f;
    const Vec4 position{edge.x * along + x + point.x, edge.y * along + point.y, edge.z * along + z + point.z,
                        edge.w * along + point.w};
    SetScriptFlag(0, 0);
    const bool strong = strength > kStrong;
    Effect* const first = World_SpawnEffect(world, strong ? &assets->strongSplashId : &assets->weakSplashId, &position, kDuration,
                                            &direction, nullptr, nullptr, nullptr);
    Effect* const second = World_SpawnEffect(world, strong ? &assets->secondStrongSplashId : &assets->secondWeakSplashId, &position, kDuration,
                                             &direction, nullptr, nullptr, nullptr);
    if (first)
        first->instance->SetParameter(kForceParam, reinterpret_cast<uintptr_t>(&force));
    if (second)
        second->instance->SetParameter(kForceParam, reinterpret_cast<uintptr_t>(&force));
    SetScriptFlag(0, 1);
}

// 0x822A5238. With a chance of five times the strength squared, a ripple decal within the radius of the point, half
// to one and a half across, starting up to a fifth of a second late.
void CollisionSplashState_AddRipple(CollisionSplashState* target, GameWorld* world, float radius,
                                            float strength, const Vec4& point)
{
    constexpr float kChance = 5.0f;         // flt_82104B08
    constexpr float kRippleStrength = 0.6f; // flt_82102F50
    constexpr uint32_t kRippleType = 1;
    if (RandomUnit() > std::min(strength * strength * kChance, 1.0f) * (g_frameTime * kXboxFrameRate))
        return;
    const float now = world->clock.time;
    if (!target->rippleDecals)
        target->rippleDecals = VolumetricDecals_GetOrCreateSet(world, kRippleType);
    if (!target->rippleDecals)
        return;
    const float size = RandomUnit() + 0.5f;
    Matrix44 placement = g_identityMatrix;
    placement.r[3].x = (radius + radius) * RandomUnit() - radius + point.x;
    placement.r[3].y = point.y;
    placement.r[3].z = (radius + radius) * RandomUnit() - radius + point.z;
    SetScriptFlag(1, 0);
    const float lifetime = RandomUnit() + 1.5f;
    const float start = RandomUnit() * 0.2f + now;
    VolumetricDecalSet_AddDecal(target->rippleDecals, &placement.r[0].x, size, 1.0f, size, kRippleStrength, start,
                                  lifetime, 0.0f, 0.0f, 1);
    SetScriptFlag(1, 1);
}

// 0x821EC8D0. Splashes from a box scale either way of the point, tested against the point itself, at a fiftieth of
// the force's flat speed up to 0.08; nothing online.
void Entity_SplashAtPoint(Entity* entity, float scale, const Vec4& point, const Vec4& force)
{
    constexpr float kOffset = 0.001f;   // flt_820FEFEC
    constexpr float kMaxScale = 0.08f;  // flt_820F6DDC
    constexpr uint16_t kFlags = 2 | 8;
    if (g_isOnline)
        return;
    const float x = (force.x + kOffset) * 0.5f;
    const float z = (force.z + kOffset) * 0.5f;
    float strength = std::sqrt(x * x + z * z) * 2.0f * 0.02f;
    strength = strength >= 0.0f ? strength : 0.0f;
    strength = strength - kMaxScale >= 0.0f ? kMaxScale : strength;
    CollisionSplashPoint record{};
    record.flags = kFlags;
    record.radius = scale;
    record.position = point;
    const Vec4 low{-scale, -scale, -scale, 0.0f};
    const Vec4 high{scale, scale, scale, 0.0f};
    const Vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
    CollisionSplashState_SplashAlongBoxEdges(&entity->collisionInfo.effects.splashes, &record, 1,
                                    reinterpret_cast<GameWorld*>(entity->world), strength, point, rotation,
                                    force, low, high);
}

namespace
{
constexpr uint32_t kPropertyBodyEntry = 0x201E; // a body's property holding its MovingPart entry
constexpr uint32_t kPropertyBreakable = 0x2016; // a body parts break off where it's touched
constexpr uint32_t kContactKept = 0x40;         // a contact with an id, whose record isn't reused
constexpr int32_t kMaxContacts = 32;
constexpr int32_t kNoContactId = -2;
} // namespace

// 0x82226410. The collision info of the body's MovingPart entry, or the entity's own without one.
CollisionInfo* Entity_GetBodyCollisionInfo(Entity* entity, void* body)
{
    if (body)
    {
        if (auto* const entry = static_cast<MovingPart*>(HavokEntity_PropertyPointer(body, kPropertyBodyEntry)))
            return &entry->collisionInfo;
    }
    return &entity->collisionInfo;
}

// 0x822A0A30. The info's own entry; for the entity's, objMsgId_Avatar_FindDamageType asks it when that's "findbymsg".
int32_t Entity_GetDamageRow(Entity* entity, void* body, void* part, const CollisionInfo* info)
{
    if (!info)
    {
        info = &entity->collisionInfo;
        for (const MovingPart* entry = entity->movingParts; body && entry < entity->movingPartsEnd; ++entry)
        {
            if (entry->body == body)
            {
                info = &entry->collisionInfo;
                break;
            }
        }
    }
    if (info != &entity->collisionInfo || info->effectRow != kCollisionEffectFindByMessage)
        return info->effectRow;

    BlockMessageFindDamageType message{};
    WorldMessage_Init(&message, kBlockMsgAvatarFindDamageType);
    message.hitPart = static_cast<Object*>(part);
    message.damageType = 0;
    reinterpret_cast<WorldEntityObject*>(entity)->HandleMessage(&message);
    return message.damageType;
}

// 0x822A0910. A cleared contact, and its record, in the collision info Entity_GetBodyCollisionInfo picks: a new one below
// 32 contacts, else the first whose record isn't kept, or null when every one is.
CollisionContact* Entity_AddContact(Entity* entity, void* body, CollisionContactRecord** record)
{
    CollisionInfo* const info = Entity_GetBodyCollisionInfo(entity, body);
    if (info->contacts.count >= kMaxContacts)
    {
        CollisionContactRecord* const records = InlineArray_Begin<CollisionContactRecord>(info->records);
        CollisionContactRecord* const end = InlineArray_End<CollisionContactRecord>(info->records);
        for (CollisionContactRecord* it = records; it < end; ++it)
        {
            if (it->flags & kContactKept)
                continue;
            CollisionContact* const contact = InlineArray_Begin<CollisionContact>(info->contacts) + (it - records);
            std::memset(static_cast<void*>(contact), 0, sizeof(CollisionContact));
            *record = it;
            return contact;
        }
        return nullptr;
    }
    auto* const added = static_cast<CollisionContactRecord*>(InlineArray_Push(&info->records));
    std::memset(static_cast<void*>(added), 0, sizeof(CollisionContactRecord));
    *record = added;
    auto* const contact = static_cast<CollisionContact*>(InlineArray_Push(&info->contacts));
    std::memset(static_cast<void*>(contact), 0, sizeof(CollisionContact));
    return contact;
}

// 0x823A8A30. The part is what breaks off the body at the key when the entity lets its bodies break (bodyFlags bit
// 0x40). Without collisionFlags bit 1 the entity is told instead and the part is the body.
CollisionContact* Entity_RecordContact(Entity* entity, void* body, uint32_t shapeEntry, Entity* other,
                                      void* otherBody, const Vec4* point, const Vec4* normal, int32_t key,
                                      const Vec4* impulse, int32_t contactId, uint32_t flags, void** part,
                                      float damageScale)
{
    if (body && part)
    {
        void* found = nullptr;
        if ((entity->bodyFlags & 0x40) && HavokEntity_HasProperty(body, kPropertyBreakable) && key != -1)
            found = BreakOffPartsRegistry_BreakOffPart(entity->world->physics.breakOffParts, body, key);
        *part = found;
    }
    if (!(entity->collisionFlags & 1))
    {
        WorldMessageContactAdded message;
        WorldMessage_Init(&message, kObjMsgAvatarContactAdded);
        message.body = body;
        message.other = other;
        reinterpret_cast<WorldEntityObject*>(entity)->HandleMessage(&message);
        if (part)
            *part = body;
        return nullptr;
    }

    CollisionContactRecord* record = nullptr;
    CollisionContact* const contact = Entity_AddContact(entity, body, &record);
    if (!contact)
        return nullptr;
    contact->body = body;
    contact->part = shapeEntry;
    contact->otherBody = otherBody;
    contact->otherPart = 0;
    contact->otherEntity = other;
    contact->flags = flags;
    contact->point = *point;
    contact->normal = Vec4{-normal->x, -normal->y, -normal->z, -normal->w};
    contact->otherVelocity = *impulse;
    contact->velocity = entity->velocity;
    const float along =
        std::fabs(impulse->x * contact->normal.x + impulse->y * contact->normal.y + impulse->z * contact->normal.z);
    contact->approachSpeed = along;
    contact->impulse = along;
    contact->damageScale = damageScale;
    contact->otherInfo = Entity_GetBodyCollisionInfo(other, otherBody);
    contact->otherSurfaceFlags = 0;
    contact->otherSurface = 4;
    contact->damageRow = contactId;
    contact->shapeKey = key;
    if (contactId != kNoContactId)
        contact->flags = flags | kContactKept;
    record->flags = contact->flags;
    record->approachSpeed = contact->approachSpeed;
    record->otherEntity = contact->otherEntity;
    return contact;
}

// 0x823A89A0. Entity_RecordContact with the body's shape table entry for the key and damageScale 1; whether it recorded
// a contact. The Xbox loads the 1 before HavokEntity_GetPartForShapeKey, which leaves it.
bool Entity_RecordContactAtShapeKey(Entity* entity, void* body, Entity* other, void* otherBody, const Vec4* point,
                          const Vec4* normal, const Vec4* impulse, int32_t key, int32_t contactId, uint32_t flags,
                          void** part)
{
    const uint32_t entry = HavokEntity_GetPartForShapeKey(body, key);
    return Entity_RecordContact(entity, body, entry, other, otherBody, point, normal, key, impulse, contactId, flags,
                               part, 1.0f) != nullptr;
}
