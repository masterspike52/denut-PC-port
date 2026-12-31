#include "game/collision_effects.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "core/asset_id.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "game/camera.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/named_assets.h"
#include "game/objects.h"
#include "game/physics_audio.h"
#include "game/physics_sounds.h"
#include "game/scene_control_common.h"
#include "game/vehicle_status.h"
#include "game/world_part_fe8.h"
#include "game/worlds.h"

extern int32_t g_impactEffectCount;        // 0x82E18260
extern int32_t g_scrapeEffectCount;        // 0x82E18264
extern int32_t g_removingCollisionEffects; // 0x82E1826C

namespace
{
constexpr int32_t kObjMsgAvatarCheckCollisionFxOverrides = 38; // objMsgId_Avatar_CheckCollisionFxOverrides

struct WorldMessageCheckCollisionFxOverrides : WorldMessage // 32 bytes on the Xbox
{
    int32_t isScrape;                // 0x04, set for a scrape
    int32_t isStrong;                // 0x08, set for a strong impact or a fast scrape
    const CollisionContact* contact; // 0x0C
    int32_t overridesOwn;            // 0x10, the answers: set when playOwn says whether the entity's surface shows
    int32_t playOwn;                 // 0x14
    int32_t overridesOther;          // 0x18, likewise with playOther for the other's
    int32_t playOther;               // 0x1C
};

// A row of the "surface_fx" asset.
struct SurfaceEffect
{
    int32_t priority;           // 0x00, its priority
    AssetId impactEffect;       // 0x04, the impact effect
    AssetId strongImpactEffect; // 0x08, a strong impact's
    AssetId scrapeEffect;       // 0x0C, the scrape effect
    AssetId fastScrapeEffect;   // 0x10, a fast scrape's
    AssetId unk14;              // 0x14
};
static_assert(sizeof(SurfaceEffect) == 24);

constexpr int32_t kMaxEffects = 20; // of each kind, in the whole world
constexpr int32_t kImpactSlots = 10;
constexpr int32_t kScrapeSlots = 5;
constexpr float kNoDuration = -1.0f; // flt_820FF2E8

constexpr uint32_t kRecordFromForce = 2;
constexpr uint32_t kRecordSliding = 4;
constexpr uint32_t kRecordCharacter = 8;
constexpr uint32_t kRecordBrokeOff = 0x40000;
constexpr uint32_t kContactOtherPlaysEffects = 0x800;
constexpr uint32_t kContactOtherAllowsEffects = 0x2000;

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

Vec4 Scale(const Vec4& v, float scale)
{
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec4 Conjugate(const Vec4& q)
{
    return Vec4{-q.x, -q.y, -q.z, q.w};
}

// The contact at the record's index.
const CollisionContact* ContactOf(const CollisionInfo* info, const CollisionContactRecord* record)
{
    const ptrdiff_t index = (reinterpret_cast<const uint8_t*>(record) - info->records.data) / info->records.elementSize;
    return reinterpret_cast<const CollisionContact*>(info->contacts.data + index * info->contacts.elementSize);
}

const SurfaceEffect* SurfaceEffects(const GameWorld* world)
{
    return static_cast<const SurfaceEffect*>(world->physics.surfaceFx);
}

// Whether the other body's surface may show an effect.
int32_t OtherMayPlay(const CollisionContact* contact)
{
    return !(contact->flags & kContactOtherPlaysEffects) && (contact->flags & kContactOtherAllowsEffects);
}

void PlaceEffect(Effect* effect, const Vec4& position, const Vec4& axis)
{
    Effect* const target = effect->instance->ownerEffect;
    target->position = position;
    target->placedPosition = position;
    target->axis = axis;
    target->placedAxis = axis;
}

void RemoveScrape(GameWorld* world, Effect*& effect)
{
    if (!effect)
        return;
    EffectManager_RemoveEffect(world->effectManager, effect);
    --g_scrapeEffectCount;
    effect = nullptr;
}

// Sets one of the script's recordsEffectsAndDecals while it keeps handles; the splashes clear one around what they
// spawn.
void SetScriptFlag(int index, uint8_t value)
{
    LevelScript* const script = Level_CurrentScript();
    if (script && script->keepsHandles && !script->isReplay)
        script->recordsEffectsAndDecals[index] = value;
}

// 0x822A4018. Clears the slot; CollisionEffects_RemoveAll counts its own removals.
void OnImpactEffectRemoved(Effect*, void* slot)
{
    *static_cast<Effect**>(slot) = nullptr;
    if (!g_removingCollisionEffects)
        --g_impactEffectCount;
}
} // namespace

// 0x822A0B00
uint8_t Entity_GetSurfaceAtContact(Entity* entity, void* body, uint32_t part, const CollisionContact* contact,
                            const CollisionInfo* info)
{
    constexpr uint32_t kInfoSecondSound = 0x10;
    if (!info)
        info = Entity_GetBodyCollisionInfo(entity, body);
    if (!(info->flags & kInfoSecondSound))
        return info->surface;
    const int32_t entry = PhysicsAudio_FindSoundAtPoint(entity, &info->sounds, reinterpret_cast<Object*>(Caff_Pointer(part)),
                                             info->position, info->rotation, contact->point);
    if (entry == -1)
        return 0;
    return static_cast<uint8_t>(reinterpret_cast<const PhysicsSound*>(g_physicsSounds)[entry].surfaceType);
}

// 0x822A2B10
void Entity_ChooseSurfaceEffects(Entity* entity, uint8_t own, uint8_t other, int32_t* playOwn, int32_t* playOther,
                            int32_t scrape, int32_t strong, const CollisionContact* contact)
{
    WorldMessageCheckCollisionFxOverrides message{};
    WorldMessage_Init(&message, kObjMsgAvatarCheckCollisionFxOverrides);
    message.isScrape = scrape;
    message.isStrong = strong;
    message.contact = contact;
    message.overridesOwn = 0;
    message.playOwn = 0;
    message.overridesOther = 0;
    message.playOther = 0;
    auto* const object = reinterpret_cast<Object*>(entity);
    object->objectClass->handleMessage(object, &message);
    const SurfaceEffect* const surfaces = SurfaceEffects(entity->world);
    *playOwn = message.overridesOwn ? message.playOwn : surfaces[other].priority >= surfaces[own].priority;
    if (*playOther)
        *playOther = message.overridesOther ? message.playOther : surfaces[own].priority >= surfaces[other].priority;
}

// 0x822A3128
bool Entity_SpawnImpactEffect(Entity* entity, Effect** slot, uint8_t surface, const CollisionContact* contact,
                                 const Vec4& axis)
{
    GameWorld* const world = entity->world;
    const ImpactEffectSettings* const limits = world->physics.impactSettings;
    const SurfaceEffect& row = SurfaceEffects(world)[surface];
    const AssetId* const id = contact->approachSpeed >= limits->strongImpactImpulse ? &row.strongImpactEffect : &row.impactEffect;
    if (!*id)
        return false;
    const float duration = Math_Remap(contact->approachSpeed, limits->minImpactImpulse, limits->longestImpactImpulse, limits->minImpactTime, limits->maxImpactTime);
    *slot = World_SpawnEffect(world, id, &contact->point, duration, &axis, nullptr, OnImpactEffectRemoved, slot);
    if (!*slot)
        return false;
    ++g_impactEffectCount;
    return true;
}

// 0x822A3F70
bool Entity_SpawnScrapeEffect(Entity* entity, Effect** slot, uint8_t surface, int32_t fast, const Vec4* axis,
                                 const CollisionContact* contact)
{
    GameWorld* const world = entity->world;
    const SurfaceEffect& row = SurfaceEffects(world)[surface];
    const AssetId* const id = fast ? &row.fastScrapeEffect : &row.scrapeEffect;
    if (!*id)
        return false;
    *slot = World_SpawnEffect(world, id, &contact->point, kNoDuration, axis, nullptr, nullptr, nullptr);
    if (!*slot)
        return false;
    ++g_scrapeEffectCount;
    return true;
}

// 0x822A2C28. Each hard enough new contact away from the live effects takes the next free slot.
void CollisionEffects_StartImpacts(CollisionEffects* effects, Entity* entity, const CollisionContactRecord* begin,
                                 const CollisionContactRecord* end, const CollisionInfo* info, const Vec4& position,
                                 const Vec4& rotation)
{
    if (g_impactEffectCount >= kMaxEffects)
        return;
    const ImpactEffectSettings* const limits = entity->world->physics.impactSettings;
    const float nearSquared = limits->impactSpacing * limits->impactSpacing;
    const Vec4 inverse = Conjugate(rotation);
    const auto live = [](const CollisionImpactEffect& slot) { return slot.ownEffect || slot.otherEffect; };

    Vec4 points[kImpactSlots];
    if (effects->impacts)
    {
        for (int32_t i = 0; i < effects->impactSlotCount; ++i)
        {
            if (live(effects->impacts[i]))
                points[i] = Add(Quat_Rotate(rotation, effects->impacts[i].localPoint), position);
        }
    }

    int32_t next = 0;
    for (const CollisionContactRecord* record = begin; record < end; ++record)
    {
        if ((record->flags & (kRecordSliding | kRecordFromForce | kRecordCharacter)) || !(record->approachSpeed > limits->minImpactImpulse))
            continue;
        const CollisionContact* const contact = ContactOf(info, record);
        if (effects->impacts)
        {
            bool close = false;
            for (int32_t i = 0; i < effects->impactSlotCount && !close; ++i)
            {
                if (!live(effects->impacts[i]))
                    continue;
                const Vec4 apart = Sub(contact->point, points[i]);
                close = !(Dot3(apart, apart) > nearSquared);
            }
            if (close)
                continue;
        }
        else
        {
            effects->impacts = static_cast<CollisionImpactEffect*>(
                Mem_AllocZeroed(sizeof(CollisionImpactEffect) * kImpactSlots));
            if (!effects->impacts)
                return;
        }

        int32_t index = next;
        while (index < effects->impactSlotCount && live(effects->impacts[index]))
            ++index;
        if (index >= effects->impactSlotCount)
            return;
        next = index + 1;

        const uint8_t own = Entity_GetSurfaceAtContact(entity, contact->body, contact->part, contact, info);
        const uint8_t other = contact->otherSurface;
        int32_t playOwn = 1;
        int32_t playOther = OtherMayPlay(contact);
        Entity_ChooseSurfaceEffects(entity, own, other, &playOwn, &playOther, 0, record->approachSpeed > limits->strongImpactImpulse, contact);
        CollisionImpactEffect& slot = effects->impacts[index];
        if (playOwn)
            playOwn = g_impactEffectCount < kMaxEffects &&
                      Entity_SpawnImpactEffect(entity, &slot.ownEffect, own, contact, Scale(contact->normal, -1.0f));
        if (playOther)
            playOther = g_impactEffectCount < kMaxEffects &&
                        Entity_SpawnImpactEffect(entity, &slot.otherEffect, other, contact, contact->normal);
        if (playOwn || playOther)
        {
            slot.localPoint = Quat_Rotate(inverse, Sub(contact->point, position));
            points[index] = contact->point;
        }
    }
}

// A slot follows one sliding contact from step to step, by how near the next one is; it starts once that lasts.
// 0x822A31F0
void CollisionEffects_UpdateScrapes(CollisionEffects* effects, Entity* entity, const CollisionContactRecord* begin,
                                 const CollisionContactRecord* end, bool held, const CollisionInfo* info,
                                 const Vec4& position, const Vec4& rotation)
{
    GameWorld* const world = entity->world;
    const ImpactEffectSettings* const limits = world->physics.impactSettings;
    const float slowSquared = limits->minScrapeSpeed * limits->minScrapeSpeed;
    const float fastSquared = limits->fastScrapeSpeed * limits->fastScrapeSpeed;
    const float nearSquared = limits->sameScrapeDistance * limits->sameScrapeDistance;
    const Vec4 inverse = Conjugate(rotation);
    const auto toLocal = [&](const Vec4& point) { return Quat_Rotate(inverse, Sub(point, position)); };

    bool used[kScrapeSlots]{};
    Vec4 points[kScrapeSlots];
    if (effects->scrapes)
    {
        for (int32_t i = 0; i < effects->scrapeSlotCount; ++i)
        {
            if (effects->scrapes[i].isUsed)
                points[i] = Add(Quat_Rotate(rotation, effects->scrapes[i].localPoint), position);
        }
    }

    for (const CollisionContactRecord* record = held ? end : begin; record < end; ++record)
    {
        if (!(record->flags & kRecordSliding) || (record->flags & kRecordCharacter))
            continue;
        const CollisionContact* const contact = ContactOf(info, record);
        const Vec4 slide = Sub(contact->velocity, contact->otherVelocity);
        const float speedSquared = Dot3(slide, slide);
        if (speedSquared <= slowSquared)
            continue;
        const uint8_t own = Entity_GetSurfaceAtContact(entity, contact->body, contact->part, contact, info);
        const uint8_t other = contact->otherSurface;
        const int32_t fast = speedSquared > fastSquared;
        int32_t playOwn = 1;
        int32_t playOther = OtherMayPlay(contact);
        Entity_ChooseSurfaceEffects(entity, own, other, &playOwn, &playOther, 1, fast, contact);
        if (!effects->scrapes)
        {
            effects->scrapes = static_cast<CollisionScrapeEffect*>(
                Mem_AllocZeroed(sizeof(CollisionScrapeEffect) * kScrapeSlots));
            if (!effects->scrapes)
                break;
        }

        int32_t free = -1;
        int32_t match = -1;
        for (int32_t i = 0; i < effects->scrapeSlotCount && match == -1; ++i)
        {
            if (!effects->scrapes[i].isUsed)
            {
                if (free == -1)
                    free = i;
                continue;
            }
            if (used[i])
                continue;
            const Vec4 apart = Sub(points[i], contact->point);
            if (Dot3(apart, apart) < nearSquared)
                match = i;
        }

        if (match != -1)
        {
            CollisionScrapeEffect& slot = effects->scrapes[match];
            if (slot.ownSurface == own && slot.otherSurface == other && slot.isFast == fast)
            {
                slot.slideTime += entity->frameTime;
                slot.localPoint = toLocal(contact->point);
                used[match] = true;
                if (slot.slideTime <= limits->scrapeDelay)
                    continue;
                const Vec4 axis = Scale(Vec3_Normalize(contact->velocity), -1.0f);
                if (slot.ownEffect || slot.otherEffect)
                {
                    if (slot.ownEffect)
                        PlaceEffect(slot.ownEffect, contact->point, axis);
                    if (slot.otherEffect)
                        PlaceEffect(slot.otherEffect, contact->point, axis);
                    continue;
                }
                if (playOwn)
                    playOwn = g_scrapeEffectCount < kMaxEffects &&
                              Entity_SpawnScrapeEffect(entity, &slot.ownEffect, own, fast, &axis, contact);
                if (playOther)
                    playOther = g_scrapeEffectCount < kMaxEffects &&
                                Entity_SpawnScrapeEffect(entity, &slot.otherEffect, other, fast, &axis, contact);
                if (!playOwn && !playOther)
                {
                    used[match] = false;
                    slot.isUsed = 0;
                }
                continue;
            }
            RemoveScrape(world, slot.ownEffect);
            RemoveScrape(world, slot.otherEffect);
        }
        if (free == -1 || !(playOwn || playOther))
            continue;
        CollisionScrapeEffect& slot = effects->scrapes[free];
        slot.isFast = fast;
        slot.localPoint = toLocal(contact->point);
        used[free] = true;
        slot.ownSurface = own;
        slot.otherSurface = other;
        slot.isUsed = 1;
    }

    if (!effects->scrapes)
        return;
    for (int32_t i = 0; i < effects->scrapeSlotCount; ++i)
    {
        if (used[i])
            continue;
        CollisionScrapeEffect& slot = effects->scrapes[i];
        RemoveScrape(world, slot.ownEffect);
        RemoveScrape(world, slot.otherEffect);
        slot.slideTime = 0.0f;
        slot.isUsed = 0;
    }
}

// 0x822A3A90. The smoke stays where the piece broke off for a second.
void CollisionEffects_UpdateBreakOffSmoke(CollisionEffects* effects, Entity* entity,
                                            const CollisionContactRecord* begin, const CollisionContactRecord* end,
                                            bool held, const CollisionInfo* info, const Vec4& position,
                                            const Vec4& rotation)
{
    constexpr float kTime = 1.0f;
    CollisionRollEffect* roll = effects->roll;
    if (roll && roll->isUsed)
    {
        bool over = held;
        if (!held && roll->timeLeft != 0.0f)
        {
            const float left = roll->timeLeft - entity->frameTime;
            roll->timeLeft = left <= 0.0f ? 0.0f : left;
            over = roll->timeLeft == 0.0f;
        }
        if (over)
        {
            if (roll->effect)
            {
                EffectManager_RemoveEffect(entity->world->effectManager, roll->effect);
                roll->effect = nullptr;
            }
            roll->isUsed = 0;
            roll->timeLeft = 0.0f;
        }
        else if (roll->effect)
        {
            PlaceEffect(roll->effect, Add(Quat_Rotate(rotation, roll->localPoint), position),
                        Quat_Rotate(rotation, roll->localAxis));
        }
        return;
    }

    const CollisionContactRecord* const record = std::find_if(
        begin, end, [](const CollisionContactRecord& candidate) { return (candidate.flags & kRecordBrokeOff) != 0; });
    if (record >= end)
        return;
    if (!roll)
    {
        roll = static_cast<CollisionRollEffect*>(Mem_AllocZeroed(sizeof(CollisionRollEffect)));
        effects->roll = roll;
        if (!roll)
            return;
    }
    const CollisionContact* const contact = ContactOf(info, record);
    AssetId id = 0;
    NamedAssets_Find("vehicleBlockBreakOffSmokeTrail", &id);
    const Vec4 axis = Scale(contact->normal, -1.0f);
    roll->effect = World_SpawnEffect(entity->world, &id, &contact->point, kNoDuration, &axis, nullptr, nullptr, nullptr);
    roll->isUsed = 1;
    roll->timeLeft = kTime;
    const Vec4 inverse = Conjugate(rotation);
    roll->localPoint = Quat_Rotate(inverse, Sub(contact->point, position));
    roll->localAxis = Quat_Rotate(inverse, axis);
}

// 0x822A4B18
void CollisionSplashState_SpawnSplashes(CollisionSplashState* target, GameWorld* world, float radius, float delay,
                                 const Vec4& position, const Vec4& velocity)
{
    constexpr float kSpread = 1.2f;         // flt_8210389C
    constexpr float kSizeRange = 2.5f;      // flt_82104B04
    constexpr float kRippleStrength = 0.6f; // flt_82102F50
    constexpr float kSplashDuration = 0.5f; // flt_82000B88
    constexpr uint32_t kRippleType = 1;
    constexpr int32_t kForceParam = 12;
    const auto between = [](float range) { return scene_control::Random() * (range + range) - range; };

    const float now = world->clock.time;
    if (target->hasSplashed && now < target->nextSplashTime)
        return;
    int32_t count = 3 * static_cast<int32_t>(radius);
    if (!count)
        count = 1;
    float height = 0.0f;
    if (world->water)
        LevelWater_GetHeight(world->water, &position.x, &height, nullptr, 0);

    if (!target->rippleDecals)
        target->rippleDecals = VolumetricDecals_GetOrCreateSet(world, kRippleType);
    if (target->rippleDecals)
    {
        Matrix44 placement = g_identityMatrix;
        for (int32_t i = 0; i < count; ++i)
        {
            const float size = scene_control::Random() * kSizeRange + 0.5f;
            placement.r[3].x = between(radius * kSpread) + position.x;
            placement.r[3].y = height;
            placement.r[3].z = between(radius * kSpread) + position.z;
            SetScriptFlag(1, 0);
            const float life = scene_control::Random() * 1.5f + 2.0f;
            const float start = scene_control::Random() * 0.3f + now;
            VolumetricDecalSet_AddDecal(target->rippleDecals, &placement.r[0].x, size, 1.0f, size, kRippleStrength,
                                          start, life, 0.0f, 0.0f, 1);
            SetScriptFlag(1, 1);
        }
    }

    const ImpactEffectSettings* const assets = world->physics.impactSettings;
    for (int32_t i = 0; i < count; ++i)
    {
        const float z = between(radius);
        const float x = between(radius);
        const Vec4 point{position.x + x, height, position.z + z, 0.0f};
        SetScriptFlag(0, 0);
        for (const AssetId* const id : {&assets->waterSplashId, &assets->secondStrongSplashId})
        {
            if (Effect* const effect =
                    World_SpawnEffect(world, id, &point, kSplashDuration, nullptr, nullptr, nullptr, nullptr))
                effect->instance->SetParameter(kForceParam, reinterpret_cast<uintptr_t>(&velocity));
        }
        SetScriptFlag(0, 1);
    }
    target->nextSplashTime = now + delay;
    target->hasSplashed = 1;
}

// 0x822A4048
void CollisionSplashState_SplashOnEntry(CollisionSplashState* target, GameWorld* world, float strength,
                                 const Vec4& position, const Vec4& velocity, const Vec4& low, const Vec4& high)
{
    constexpr float kReach = 20.0f; // flt_821024E4
    constexpr float kAbove = 1.0f;
    const float width = std::min(high.x - low.x, high.z - low.z);
    const float delay = (scene_control::Random() * 0.2f + 0.6f) * strength;
    CollisionSplashState_SpawnSplashes(target, world, width * 0.7f, delay, position,
                                Vec4{velocity.x, 0.0f, velocity.z, 0.0f});

    for (uint32_t viewport = 0; viewport < 2; ++viewport)
    {
        const ViewportView& override = g_viewportViews[viewport];
        const Matrix44& view = override.isActive ? override.view : g_viewMatrix;
        const Vec4& origin = view.r[3];
        const Vec4 eye{-Dot3(origin, view.r[0]), -Dot3(origin, view.r[1]), -Dot3(origin, view.r[2]), 0.0f};
        float height;
        if (world->water && LevelWater_GetHeight(world->water, &eye.x, &height, nullptr, 0) &&
            !(eye.y - height > kAbove))
            continue;
        const Vec4 apart = Sub(position, eye);
        if (std::sqrt(Dot3(apart, apart)) >= kReach)
            continue;
        const auto drops = static_cast<uint32_t>(scene_control::Random() * 10.0f + 10.0f);
        for (uint32_t i = 0; i < drops; ++i)
            ScreenDroplets_AddTrail(world->screenDroplets, 1.0f, 1.0f, viewport);
    }
}

// 0x8221E6C0
void CollisionSplashState_Update(CollisionSplashState* target, const PhysicsWaterState* water, const Entity* entity,
                                 float mass, const Vec4& position, const Vec4& rotation, const Vec4& velocity,
                                 const Vec4& low, const Vec4& high)
{
    constexpr float kShallow = 0.5f;
    constexpr float kMinSpeed = 0.01f;      // flt_821051C0
    constexpr float kWakeScale = 0.02f;     // flt_82100640
    constexpr float kMaxWake = 0.08f;       // flt_820F6DDC
    constexpr float kEnergyScale = 0.000001f; // flt_821099B8
    if (target->splashDelay != 0.0f)
    {
        const float left = target->splashDelay - entity->frameTime;
        target->splashDelay = left <= 0.0f ? 0.0f : left;
    }
    if (target->splashDelay > 0.0f)
        return;

    GameWorld* const world = entity->world;
    const int32_t in = water->isInWater;
    int32_t under = in;
    if (in)
    {
        float height;
        if (world->water && LevelWater_GetHeight(world->water, &position.x, &height, nullptr, 0) &&
            height - position.y < kShallow)
            under = 0;
        const float speed = std::sqrt(velocity.x * velocity.x + velocity.z * velocity.z);
        if (target->wasInWater && speed > kMinSpeed)
        {
            float scale = std::clamp(speed * kWakeScale, 0.0f, kMaxWake);
            if (velocity.y > 1.0f)
                scale /= velocity.y;
            if (water->splashPoints->count)
                CollisionSplashState_SplashAlongBoxEdges(target, InlineArray_Begin<const CollisionSplashPoint>(*water->splashPoints),
                                                water->splashPoints->count, world, scale, position, rotation, velocity, low,
                                                high);
        }
    }
    if (!target->wasUnder && under)
        CollisionSplashState_SplashOnEntry(target, world, Dot3(velocity, velocity) * mass * kEnergyScale, position, velocity,
                                    low, high);
    target->wasInWater = in;
    target->wasUnder = under;
}

// 0x822A2840
void CollisionEffects_Update(CollisionEffects* effects, Entity* entity, const CollisionContactRecord* begin,
                                 const CollisionContactRecord* end, const PhysicsWaterState* water, float mass,
                                 const CollisionInfo* info, bool held, const Vec4& position, const Vec4& rotation,
                                 const Vec4& low, const Vec4& high, const Vec4& velocity)
{
    if (effects->settleTime != 0.0f)
    {
        const float left = effects->settleTime - entity->frameTime;
        effects->settleTime = left <= 0.0f ? 0.0f : left;
    }
    held = held || Entity_AreCollisionEffectsHeld(entity);
    if (!held)
        CollisionEffects_StartImpacts(effects, entity, begin, end, info, position, rotation);
    CollisionEffects_UpdateScrapes(effects, entity, begin, end, held, info, position, rotation);
    CollisionEffects_UpdateBreakOffSmoke(effects, entity, begin, end, held, info, position, rotation);
    CollisionSplashState_Update(&effects->splashes, water, entity, mass, position, rotation, velocity, low, high);
    effects->mayPlay = !held;
}
