#include "game/effect_manager.h"

#include <cstring>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/vector_constants.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/effect_lists.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/fx_blobs.h"
#include "game/gpu_particles.h"
#include "game/post_process.h"
#include "game/render_frame.h"
#include "game/replay_recorder.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

namespace
{
// The systems Game_RenderFrame_helper_82220A30 ticks after 0x3C and 0x78 and the lists, by index into systems.
constexpr int kTickedSystems[] = {0, 1, 2, 3, 5, 6, 7, 10, 13, 14, 15, 16, 17, 18, 20};

void TickSystem(EffectSystem* system, GameWorld* world, float time)
{
    if (system)
        system->vf3(world, time);
}

// The list for each of the four passes.
EffectList& UpdateList(EffectManager* manager, uint32_t pass)
{
    switch (pass)
    {
    case 0:
        return manager->nullEffects;
    case 1:
        return manager->secondPassEffects;
    case 2:
        return manager->firstPassEffects;
    default:
        return manager->particleEffects;
    }
}

// Tries the effect's lists from particleEffects down; nullEffects only when asked.
bool RemoveFromLists(EffectManager* manager, Effect* effect, bool includeFirst)
{
    EffectManager* owner = effect->manager ? effect->manager : manager;
    if (EffectList_RemoveEffect(effect, &owner->particleEffects) || EffectList_RemoveEffect(effect, &owner->secondPassEffects) ||
        EffectList_RemoveEffect(effect, &owner->firstPassEffects))
        return true;
    return includeFirst && EffectList_RemoveEffect(effect, &owner->nullEffects);
}

// The direction through the matrix's rows 0 to 2.
Vec4 TransformDirection(const Matrix44& m, const Vec4& v)
{
    const auto lane = [&](float Vec4::*c) { return v.x * (m.r[0].*c) + (v.y * (m.r[1].*c) + v.z * (m.r[2].*c)); };
    return {lane(&Vec4::x), lane(&Vec4::y), lane(&Vec4::z), lane(&Vec4::w)};
}

// The point through the matrix, row 3 added.
Vec4 TransformPoint(const Matrix44& m, const Vec4& v)
{
    const auto lane = [&](float Vec4::*c) {
        return v.x * (m.r[0].*c) + (v.y * (m.r[1].*c) + (v.z * (m.r[2].*c) + (m.r[3].*c)));
    };
    return {lane(&Vec4::x), lane(&Vec4::y), lane(&Vec4::z), lane(&Vec4::w)};
}

// Carries the effect's placed vectors through the frame: placedPosition as a point, the axes as directions.
void PlaceThrough(Effect* effect, const Matrix44& frame)
{
    effect->placedPosition = TransformPoint(frame, effect->placedPosition);
    effect->placedXAxis = TransformDirection(frame, effect->placedXAxis);
    effect->placedYAxis = TransformDirection(frame, effect->placedYAxis);
    effect->placedAxis = TransformDirection(frame, effect->placedAxis);
}

// Sets the placed vectors from the effect's own through the frame.
void PlaceFrom(Effect* effect, const Matrix44& frame)
{
    effect->placedPosition = TransformPoint(frame, effect->position);
    effect->placedXAxis = TransformDirection(frame, effect->xAxis);
    effect->placedYAxis = TransformDirection(frame, effect->yAxis);
    effect->placedAxis = TransformDirection(frame, effect->axis);
}
} // namespace

// 0x82220E40. Places the effect's locator: through its bone in the world's slot when it has one, then through the
// frame it follows or its own transform; the frame only counts when transform changed or it follows one.
void Common_util_82220E40(EffectInstance* handle, GameWorld* world, bool evenIfInactive)
{
    Effect* const effect = handle->ownerEffect;
    if ((!effect->isActive && !evenIfInactive) || effect->skipsPlacement)
    {
        effect->transformChanged = 0;
        return;
    }
    if (!effect->followedFrame && !effect->transformChanged)
    {
        effect->transformChanged = 0;
        return;
    }
    if (effect->boneIndex != -1)
    {
        const uint32_t slot = world ? world->frameIndex : 0;
        Matrix44 bone;
        Class82004438_util_82211A40(&bone, static_cast<const EntityBones*>(effect->boneBuffers[slot]), effect->boneIndex);
        PlaceFrom(effect, bone);
        PlaceThrough(effect, effect->followedFrame ? *effect->followedFrame : effect->transform);
    }
    else
    {
        PlaceFrom(effect, effect->followedFrame ? *effect->followedFrame : effect->transform);
    }
    effect->wasPlaced = 1;
    effect->transformChanged = 0;
}

// 0x82220A30. Ticks the manager's systems and counts down each listed effect, removing those whose time ran out.
void Game_RenderFrame_helper_82220A30(EffectManager* manager, GameWorld* world, float time)
{
    TickSystem(manager->systems[4], world, time);  // 0x3C
    TickSystem(manager->systems[19], world, time); // 0x78
    for (uint32_t pass = 0; pass < 4; ++pass)
    {
        Effect* effect = UpdateList(manager, pass).head;
        while (effect)
        {
            effect->wasPlaced = 0;
            if (effect->isActive && !(effect->strength <= 0.0f) && !effect->skipsPlacement)
                Common_util_82220E40(static_cast<EffectInstance*>(effect->instanceBlock), world, false);
            if (effect->timeLeft != -1.0f)
            {
                effect->timeLeft -= time - effect->lastUpdateTime;
                if (!(effect->timeLeft > 0.0f))
                {
                    Effect* next = effect->next;
                    if (Common_util_821ED860(manager, effect))
                    {
                        effect = next;
                        continue;
                    }
                }
            }
            effect->lastUpdateTime = time;
            effect = effect->next;
        }
    }
    for (int index : kTickedSystems)
        TickSystem(manager->systems[index], world, time);

    if (!(time - manager->lastCleanupTime <= 10.0f))
    {
        manager->lastCleanupTime = time;
        for (int index : {0, 3, 1}) // 0x2C, 0x38, 0x30
        {
            if (EffectSystem* system = manager->systems[index])
                system->vf9(time);
        }
    }
}

// 0x822117F8. Pass 0's effects: system 3's vf6, the 0x14 list's instances, then the systems' draws, system 0's with
// the viewport's first shadow texture on sampler 16.
void Game_RenderFrame_helper_822117F8(EffectManager* manager, GameWorld* world, float time, int32_t viewport)
{
    const auto view = static_cast<uint32_t>(viewport);
    if (EffectSystem* system = manager->systems[3])
        system->vf6(time, view);
    for (Effect* effect = manager->firstPassEffects.head; effect; effect = effect->next)
        static_cast<EffectInstance*>(effect->instanceBlock)->vf0(time, view);
    for (int index : {20, 13, 10}) // 0x7C, 0x60, 0x54
    {
        if (EffectSystem* system = manager->systems[index])
            system->vf8(time, view);
    }
    WorldRenderer* const renderer = world->renderer;
    auto* const avatar = static_cast<Entity*>(world->background);
    if (D3DTexture* shadow = renderer->targets[renderer->filledBuffer]->shadowTextures[viewport][0])
    {
        D3DDevice_SetTexture(g_device, 16, shadow, 1ull << 15);
        if (avatar)
            Game_shared_82319720(world, avatar);
    }
    if (EffectSystem* system = manager->systems[0])
        system->vf7(time, view);
    D3DDevice_SetTexture(g_device, 16, nullptr, 1ull << 15);
    if (EffectSystem* system = manager->systems[3])
        system->vf7(time, view);
    for (int index : {15, 17}) // 0x68, 0x70
    {
        if (EffectSystem* system = manager->systems[index])
            system->vf8(time, view);
    }
    if (world->environment->isUnderwater[viewport])
    {
        if (EffectSystem* system = manager->systems[6])
            system->vf6(time, view);
    }
}

namespace
{
// The viewport's first shadow texture on sampler 16, with the avatar's shadow constants when there is one.
void BindShadow(EffectManager* manager, int32_t viewport)
{
    GameWorld* const world = manager->world;
    auto* const avatar = static_cast<Entity*>(world->background);
    WorldRenderer* const renderer = world->renderer;
    if (D3DTexture* shadow = renderer->targets[renderer->filledBuffer]->shadowTextures[viewport][0])
    {
        D3DDevice_SetTexture(g_device, 16, shadow, 1ull << 15);
        if (avatar)
            Game_shared_82319720(world, avatar);
    }
}
} // namespace

// 0x821D4E48. The scene pass's particles: system 0's vf6 with the shadow bound.
void Game_RenderFrame_helper_821D4E48(EffectManager* manager, float time, int32_t viewport)
{
    BindShadow(manager, viewport);
    if (EffectSystem* system = manager->systems[0])
        system->vf6(time, static_cast<uint32_t>(viewport));
    D3DDevice_SetTexture(g_device, 16, nullptr, 1ull << 15);
}

// 0x8223C178. Particles over the scene copy: system 0's buffers flagged for it on sampler 1's copy, then system 8's
// vf8, with the shadow bound.
void Game_RenderFrame_helper_8223C178(EffectManager* manager, float time, int32_t viewport)
{
    BindShadow(manager, viewport);
    if (auto* const system = static_cast<ParticleSystem*>(manager->systems[0]))
    {
        ParticleSystem::BufferNode* node = system->firstBuffer;
        D3DDevice_SetTexture(g_device, 1, Common_util_82208B50(), 1ull << 30);
        for (; node; node = node->next)
        {
            if (node->drawsOverSceneCopy)
                Common_util_821F9DC8(node->buffer, time, static_cast<uint32_t>(viewport), true);
        }
    }
    if (EffectSystem* system = manager->systems[8])
        system->vf8(time, static_cast<uint32_t>(viewport));
    D3DDevice_SetTexture(g_device, 16, nullptr, 1ull << 15);
}

// 0x82234D90. Pass 1's effects: the 0x1C list's instances, then system 0's vf8.
void Game_RenderFrame_helper_82234D90(EffectManager* manager, float time, int32_t viewport)
{
    const auto view = static_cast<uint32_t>(viewport);
    Game_util_821EFD38(g_device, 0, 64, 64);
    for (Effect* effect = manager->secondPassEffects.head; effect; effect = effect->next)
        static_cast<EffectInstance*>(effect->instanceBlock)->vf0(time, view);
    if (EffectSystem* system = manager->systems[0])
        system->vf8(time, view);
    Game_RenderFrame_helper_821FE748(manager->world, viewport);
}

// 0x821F50C8. Pass 2's effects. When systems 5, 7, 9 or 12 have something to draw, or the world's chameleon
// effect is asked for, the viewport's frame is resolved first; system 6 resolves with flag 4 unless it's underwater.
void Game_RenderFrame_helper_821F50C8(EffectManager* manager, float time, int32_t viewport)
{
    // The Xbox first clears any of systems 5, 7, 9 and 12 below 0x3FFFFFFF, which no heap pointer is.
    constexpr int kResolving[] = {5, 7, 9, 12}; // 0x40, 0x48, 0x50, 0x5C
    const auto view = static_cast<uint32_t>(viewport);
    Game_util_821EFD38(g_device, 0, 64, 64);
    GameWorld* const world = manager->world;
    bool resolve = false;
    for (int index : kResolving)
    {
        EffectSystem* const system = manager->systems[index];
        if (system && static_cast<uint8_t>(system->vf5(view)))
        {
            resolve = true;
            break;
        }
    }
    if (resolve || world->chameleon.isRequested[viewport])
    {
        D3DRect rect;
        Viewport_GetSplitScreenPixelRect(view, &rect, Game_util_821FFF38(viewport));
        D3DDevice_Resolve(g_device, 0, &rect, Game_util_821FFF38(viewport), nullptr, 0, 0, nullptr, 0.0f, 0,
                          nullptr);
    }
    const int32_t skipLaser = world->environment->isUnderwater[viewport];
    EffectSystem* const laser = manager->systems[6];
    if (!skipLaser && laser && static_cast<uint8_t>(laser->vf5(view)))
    {
        D3DRect rect;
        Viewport_GetSplitScreenPixelRect(view, &rect, Common_util_82208B50());
        D3DDevice_Resolve(g_device, 4, &rect, Common_util_82208B50(), nullptr, 0, 0, nullptr, 0.0f, 0, nullptr);
    }
    for (int index : {5, 7})
    {
        if (EffectSystem* system = manager->systems[index])
            system->vf8(time, view);
    }
    if (!skipLaser && manager->systems[6])
        manager->systems[6]->vf8(time, view);
    for (int index : {9, 12, 18}) // 0x50, 0x5C, 0x74
    {
        if (EffectSystem* system = manager->systems[index])
            system->vf8(time, view);
    }
}

// 0x823184D0. Removes each effect in the array from its lists, then frees the array.
void EffectManager_DestroyEffectArray(EffectManager* manager, Effect** effects, uint32_t count)
{
    if (!effects)
        return;
    for (uint32_t i = 0; i < count; ++i)
    {
        if (effects[i])
        {
            RemoveFromLists(manager, effects[i], true);
            effects[i] = nullptr;
        }
    }
    Mem_Free(effects);
}

// 0x821ED860. Removes the effect from its manager's particleEffects, secondPassEffects or firstPassEffects list; true
// if it was on one, or is null.
bool Common_util_821ED860(EffectManager* manager, Effect* effect)
{
    if (!effect)
        return true;
    return RemoveFromLists(manager, effect, false);
}

// 0x82318B68. Finds the list's effect with the same id, releases what it holds and frees it.
bool EffectList_RemoveEffect(Effect* effect, EffectList* list)
{
    Effect* previous = nullptr;
    Effect* found = list->head;
    if (!found)
        return false;
    while (found->id != effect->id)
    {
        previous = found;
        found = found->next;
        if (!found)
            return false;
    }
    if (found->removeCallback)
        found->removeCallback(effect, found->removeContext);
    if (found->system)
        found->system->vf2(effect);
    else if (found->instanceBlock)
    {
        Mem_Free(found->instanceBlock);
        found->instanceBlock = nullptr;
    }
    if (found->asset)
    {
        if (!found->skipsAssetRelease)
        {
            if (found->assetIsHeapBlock)
                Mem_Free(found->asset);
            else
                Asset_Release(found->asset);
        }
        found->asset = nullptr;
    }
    if (found == list->tail)
        list->tail = previous;
    if (previous)
        previous->next = found->next;
    else
        list->head = found->next;
    Mem_Free(found);
    Level_util(effect);
    return true;
}

// 0x82319570. Unlike EffectList_RemoveEffect it always tells system and leaves instanceBlock alone.
void EffectList_DestroyMatchingFlags(uint32_t flags, EffectList* list)
{
    Effect* previous = nullptr;
    Effect* effect = list->head;
    while (effect)
    {
        Effect* const next = effect->next;
        if (!(effect->flags & flags))
        {
            previous = effect;
            effect = next;
            continue;
        }
        if (effect->removeCallback)
            effect->removeCallback(effect, effect->removeContext);
        effect->system->vf2(effect);
        if (effect->asset)
        {
            if (!effect->skipsAssetRelease)
            {
                if (effect->assetIsHeapBlock)
                    Mem_Free(effect->asset);
                else
                    Asset_Release(effect->asset);
            }
            effect->asset = nullptr;
        }
        if (effect == list->tail)
            list->tail = previous;
        if (previous)
            previous->next = next;
        else
            list->head = next;
        Level_util(effect);
        Mem_Free(effect);
        effect = next;
    }
}

// 0x823ACDD0
void WorldHook2_util_823ACDD0(GameWorld* world, uint32_t flags)
{
    EffectManager* const manager = world->effectManager;
    if (!manager)
        return;
    EffectList_DestroyMatchingFlags(flags, &manager->firstPassEffects);
    EffectList_DestroyMatchingFlags(flags, &manager->secondPassEffects);
    EffectList_DestroyMatchingFlags(flags, &manager->particleEffects);
}

// 0x82244C00. Nothing while the manager's blocksSpawning is set; type 27 ids make a group, others the loaded asset's
// effect.
Effect* Effect_Spawn(EffectManager* manager, const AssetId* id, void* params, bool heldBySpawner, int32_t flags,
                     const AssetId* colour, float time, float duration, EffectRemoveCallback callback, void* context)
{
    constexpr uint32_t kAssetTypeEffectGroup = 27;
    constexpr uint32_t kEmptyIdType = 0x58; // what the type of an empty id reads as
    if (manager->blocksSpawning)
        return nullptr;
    const uint32_t type = *id ? *id >> 24 : kEmptyIdType;
    Effect* effect;
    if (type == kAssetTypeEffectGroup)
    {
        effect = EffectManager_CreateGroup(manager, id, params, false, heldBySpawner, static_cast<uint32_t>(flags), time,
                                           duration, callback, context);
    }
    else
    {
        void* const asset = Asset_Get(id, 0);
        if (!asset)
            return nullptr;
        effect = EffectManager_CreateEffect(manager, asset, 0, params, false, heldBySpawner, flags, time, 0, colour, duration,
                                            callback, context);
    }
    if (effect)
        LevelScript_AddEffect(effect, id, params, heldBySpawner, flags, colour, false, duration, 0);
    return effect;
}

// 0x823A9100. Spawns at the world's time; a zero duration means none, and only exactly -1 asks for no end.
Effect* World_SpawnEffect(GameWorld* world, const AssetId* id, const Vec4* position, float duration,
                          const Vec4* axis, const AssetId* colour, EffectRemoveCallback callback, void* context)
{
    constexpr float kNoDuration = -1.0f; // flt_820FF2E8
    const float time = world->clock.time;
    EffectSpawnBlock block;
    std::memset(&block, 0, sizeof(block));
    block.placedPosition = *position;
    block.position = *position;
    block.marker = kEffectSpawnMarker;
    block.placementFlags[0] = 1;
    const Vec4 direction = axis ? *axis : Vec4{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w}; // v72
    block.placedAxis = direction;
    block.axis = direction;
    block.boneBuffers = 0;
    block.boneIndex = 0xFFFFFFFFu;
    block.placementFlags[3] = 0;
    return Effect_Spawn(world->effectManager, id, &block, duration == kNoDuration, 0, colour, time,
                        duration == 0.0f ? kNoDuration : duration, callback, context);
}

// 0x82319660. Mem_Alloc'd and only partly set; the caller fills in its system, instance and manager.
Effect* Effect_Alloc(const void* params, uint32_t flags, float time, float duration, EffectRemoveCallback callback,
                     void* context)
{
    static_assert(offsetof(Effect, name) - offsetof(Effect, position) == sizeof(EffectSpawnBlock));
    static_assert(offsetof(Effect, followedFrame) - offsetof(Effect, position) == offsetof(EffectSpawnBlock, followedFrame));
    static_assert(offsetof(Effect, boneBuffers) - offsetof(Effect, position) == offsetof(EffectSpawnBlock, boneBuffers));
    auto* const effect = static_cast<Effect*>(Mem_Alloc(sizeof(Effect)));
    effect->timeLeft = duration;
    effect->next = nullptr;
    effect->lastUpdateTime = time;
    effect->flags = flags;
    std::memcpy(&effect->position, params, sizeof(EffectSpawnBlock));
    effect->name[0] = '\0';
    effect->isActive = 1;
    effect->strength = 1.0f; // flt_82000C1C
    effect->firstViewportAlpha = 1.0f;
    effect->secondViewportAlpha = 1.0f;
    effect->assetIsHeapBlock = 0;
    effect->skipsAssetRelease = 0;
    effect->instance = nullptr;
    effect->vehicle = nullptr;
    effect->shownInViewport[0] = 1;
    effect->shownInViewport[1] = 1;
    effect->removeCallback = callback;
    effect->removeContext = context;
    return effect;
}

// 0x823199F0
void EffectParams_Init(EffectSpawnBlock* block)
{
    std::memset(block, 0, sizeof(EffectSpawnBlock));
    block->marker = kEffectSpawnMarker;
}

void EffectSpawnBlock_ToXbox(const EffectSpawnBlock* block, EffectSpawnBlockXbox* out)
{
    *out = {};
    std::memcpy(out->sharedPart, block, sizeof(out->sharedPart));
    out->boltIndex = block->boltIndex;
    out->boltColour = block->boltColour;
    out->ringCount = block->ringCount;
    out->bulge = block->bulge;
    out->boneIndex = block->boneIndex;
    out->marker = block->marker;
    std::memcpy(out->unkF4, block->unkF4, sizeof(out->unkF4));
}

void EffectSpawnBlock_FromXbox(const EffectSpawnBlockXbox* block, EffectSpawnBlock* out)
{
    *out = {};
    std::memcpy(static_cast<void*>(out), block->sharedPart, sizeof(block->sharedPart));
    out->boltIndex = block->boltIndex;
    out->boltColour = block->boltColour;
    out->ringCount = block->ringCount;
    out->bulge = block->bulge;
    out->boneIndex = block->boneIndex;
    out->marker = block->marker;
    std::memcpy(out->unkF4, block->unkF4, sizeof(out->unkF4));
}

// 0x82318588. Each kind's system is made the first time; the Xbox also drops a system pointer under 0x40000000 as
// bad, and past kind 4 reads instanceBlock unset.
Effect* EffectManager_CreateEffect(EffectManager* manager, void* asset, int32_t skipsAssetRelease, void* params, bool heldByModel, bool heldBySpawner,
                                   int32_t flags, float time, void* followedParticle, const AssetId* colour, float duration,
                                   EffectRemoveCallback callback, void* context)
{
    Effect* const effect = Effect_Alloc(params, static_cast<uint32_t>(flags), time, duration, callback, context);
    effect->heldByModel = heldByModel;
    effect->heldBySpawner = heldBySpawner;
    effect->isFinished = 0;
    effect->asset = asset;
    effect->assetIsHeapBlock = 0;
    effect->skipsAssetRelease = static_cast<uint8_t>(skipsAssetRelease);
    effect->manager = manager;

    EffectSystem*& particles = manager->systems[0];
    const auto makeParticles = [&] {
        if (!particles)
            particles = new ParticleSystem(manager, manager->world);
    };
    EffectInstance* instance = nullptr;
    EffectList* list = nullptr;
    switch (*static_cast<const uint32_t*>(asset))
    {
    case 0:
        makeParticles();
        effect->system = particles;
        instance = particles->vf1(asset, effect, time, colour, followedParticle);
        list = &manager->particleEffects;
        break;
    case 1:
        if (!manager->systems[1])
            manager->systems[1] = new FxBlobsSystem(manager);
        effect->system = manager->systems[1];
        instance = manager->systems[1]->vf1(asset, effect, time, colour, followedParticle);
        list = &manager->secondPassEffects;
        break;
    case 2:
        if (!manager->systems[2])
            manager->systems[2] = new ExplosionEffectSystem(manager);
        makeParticles();
        effect->system = manager->systems[2];
        instance = manager->systems[2]->vf1(asset, effect, time, colour, particles);
        list = &manager->firstPassEffects;
        break;
    case 3:
        if (!manager->systems[3])
            manager->systems[3] = new QuadParticleSystem(manager);
        effect->system = manager->systems[3];
        instance = manager->systems[3]->vf1(asset, effect, time, colour, followedParticle);
        list = &manager->particleEffects;
        break;
    case 4:
        if (!manager->systems[4])
            manager->systems[4] = new EffectListSystem(manager);
        effect->system = manager->systems[4];
        instance = manager->systems[4]->vf1(asset, effect, time, colour, followedParticle);
        list = &manager->firstPassEffects;
        break;
    default:
        break;
    }
    effect->instanceBlock = instance;

    if (!instance)
    {
        if (asset && !skipsAssetRelease) // assetIsHeapBlock was just cleared, so the asset is released, not freed
            Asset_Release(asset);
        effect->asset = nullptr;
        Mem_Free(effect);
        return nullptr;
    }
    if (list->head)
        list->tail->next = effect;
    else
        list->head = effect;
    list->tail = effect;
    effect->id = manager->nextEffectId++;
    effect->instance = instance;
    return effect;
}

// 0x823189E0. Makes the manager's group system the first time; the Xbox links the node even without an instance.
Effect* EffectManager_CreateGroup(EffectManager* manager, const AssetId* id, const void* params, bool heldByModel, bool heldBySpawner,
                                  uint32_t flags, float time, float duration, EffectRemoveCallback callback,
                                  void* context)
{
    Effect* const effect = Effect_Alloc(params, flags, time, duration, callback, context);
    effect->heldByModel = heldByModel;
    effect->heldBySpawner = heldBySpawner;
    effect->isFinished = 0;
    effect->manager = manager;
    effect->asset = nullptr;
    if (!manager->systems[kEffectGroupSystem])
        manager->systems[kEffectGroupSystem] = new EffectGroupSystem(manager);
    auto* const system = static_cast<EffectGroupSystem*>(manager->systems[kEffectGroupSystem]);
    effect->system = system;
    auto* const instance = new EffectGroupInstance(effect, &system->manager->world->particles, *id, time);
    auto* const node = static_cast<EffectRenderer::Node*>(Mem_Alloc(sizeof(EffectRenderer::Node)));
    node->instance = instance;
    node->next = system->firstNode;
    system->firstNode = node;
    effect->instanceBlock = instance;
    effect->instance = instance;
    if (!instance)
    {
        Mem_Free(effect);
        return nullptr;
    }
    EffectList& list = manager->particleEffects;
    if (list.head)
        list.tail->next = effect;
    else
        list.head = effect;
    list.tail = effect;
    effect->id = manager->nextEffectId++;
    return effect;
}

// 0x822F6CC8, EffectSystem's deleting destructor: there's nothing to destroy, then Mem_Free.

// 0x8232BE50. Unlinks and deletes the instance of the effect with the same id; false when there's none.
bool EffectRenderer::vf2(Effect* effect)
{
    Node* previous = nullptr;
    Node* node = firstNode;
    if (!node)
        return false;
    while (node->instance->ownerEffect->id != effect->id)
    {
        previous = node;
        node = node->next;
        if (!node)
            return false;
    }
    if (previous)
        previous->next = node->next;
    else
        firstNode = node->next;
    delete node->instance;
    Mem_Free(node);
    return true;
}

// 0x82317638. Parameter 0 records the change of isActive with event 66 or 67. Parameter 1 falls into 18 on the
// Xbox, so its float's bits also index shownInViewport.
int32_t EffectInstance::vf1(int32_t param, uintptr_t value)
{
    Effect* const effect = ownerEffect;
    switch (static_cast<uint32_t>(param))
    {
    case 0:
        if (!effect)
            return 0;
        effect->isActive = static_cast<int32_t>(value);
        if (effect->isActive)
            Common_shared(effect);
        else
            vehicleBlockEnergyShield_util_821DA818(effect);
        return 1;
    case 1:
        if (effect)
        {
            const auto bits = static_cast<uint32_t>(value);
            std::memcpy(&effect->strength, &bits, sizeof(bits));
        }
        [[fallthrough]];
    case 18:
        if (effect)
            effect->shownInViewport[static_cast<uint32_t>(value)] = 1;
        return 0;
    case 19:
        if (effect)
            effect->shownInViewport[static_cast<uint32_t>(value)] = 0;
        return 0;
    default:
        return 0;
    }
}

// 0x823176F8. The Xbox first clears any system value below 0x3FFFFFFF, which isn't a heap address there; slot 13's
// delete clears slot 10 instead of itself.
void Level_Destroy_helper_823176F8(EffectManager* manager)
{
    constexpr size_t kOrder[] = {4, 19, 2, 0, 1, 3, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 20};
    for (const size_t index : kOrder)
    {
        if (EffectSystem* const system = manager->systems[index])
        {
            delete system;
            manager->systems[index == 13 ? 10 : index] = nullptr;
        }
    }
    EffectList* const lists[4] = {&manager->nullEffects, &manager->secondPassEffects, &manager->firstPassEffects, &manager->particleEffects};
    for (int32_t i = 0; i < 4; ++i)
    {
        for (Effect* effect = lists[i]->head; effect;)
        {
            Effect* const next = effect->next;
            if (effect->asset)
            {
                if (!effect->skipsAssetRelease)
                {
                    if (effect->assetIsHeapBlock)
                        Mem_Free(effect->asset);
                    else
                        Asset_Release(effect->asset);
                }
                effect->asset = nullptr;
            }
            if (i == 0 && effect->instanceBlock)
            {
                Mem_Free(effect->instanceBlock);
                effect->instanceBlock = nullptr;
            }
            Level_util(effect);
            Mem_Free(effect);
            effect = next;
        }
        lists[i]->head = nullptr;
        lists[i]->tail = nullptr;
    }
}
