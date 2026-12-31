#include "game/fx_blobs.h"

#include <bit>
#include <cmath>
#include <cstring>

#include "core/array.h"
#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/audio_main.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/global_shaders.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/post_process.h"
#include "game/vertex_word.h"
#include "game/world_query.h"
#include "libraries/d3d.h"
#include "libraries/havok.h"

// 0x82D9B0C0. The colour of each blob type, 0xRRGGBBAA; type 0 takes the effect manager's blobColour.
const uint32_t kBlobTypeColours[3] = {0, 0xE099055F, 0xFF00009F};

namespace
{
constexpr uint32_t kMaxBlobs = 100000;
constexpr uint32_t kEdramFormat = 0x1A220197;
constexpr uint32_t kSurfaceFormat = 0x1A2201BF;
constexpr uint32_t kTextureFormat = 0x1A22AB60;
constexpr uint32_t kLockFlags = 0x3000000;
constexpr uint32_t kBlobLayers = 166;
constexpr float kByteScale = 1.0f / 255.0f;   // flt_82109874
constexpr float kAxisEpsilon = 0.0001f;        // flt_82100058, also how far a bounce lifts a blob off the surface
constexpr float kNearCamera = 9000000.0f;      // 3000 squared
constexpr float kFrameStep = 0.033333335f;     // a 30th of a time unit
constexpr float kMotionScale = 0.9f;           // flt_820FF150
constexpr float kFollowScale[7] = {1.0f, 0.9f, 0.8f, 0.7f, 0.6f, 0.5f, 0.4f};
constexpr float kCorners[4][2] = {{-2.0f, 2.0f}, {2.0f, 2.0f}, {2.0f, -2.0f}, {-2.0f, -2.0f}};

constexpr D3DVertexElement kBallElements[] = {
    {0, 0, 0x1A23A6, 0, 0, 0, 0},  // the position
    {0, 16, 0x2C235F, 0, 0, 1, 0}, // the corner
    {0, 20, 0x2C23A5, 0, 5, 0, 0}, // the start and end times
    {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0},
};
constexpr D3DVertexElement kScreenElements[] = {
    {0, 0, 0x2C23A5, 0, 0, 0, 0},
    {0, 8, 0x2C23A5, 0, 5, 0, 0},
    {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0},
};

float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFF) | 0x3F800000) - 1.0f;
}

float RandomRange(float low, float high)
{
    const float unit = RandomUnit();
    return (high - low) * unit + low;
}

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

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec4 TransformPoint(const Matrix44& m, const Vec4& p)
{
    return Add(Add(Add(Scale(m.r[0], p.x), Scale(m.r[1], p.y)), Scale(m.r[2], p.z)), m.r[3]);
}

// Sets side to the axis turned flat, normalized, and up to the axis across it. When the axis is vertical up is
// left alone: the Xbox stores stale vector registers to both.
void Basis(const Vec4& axis, Vec4* side, Vec4* up)
{
    *side = Vec4{-axis.z, 0.0f, axis.x, 0.0f};
    if (side->x < kAxisEpsilon && side->x > -kAxisEpsilon && side->z < kAxisEpsilon && side->z > -kAxisEpsilon)
        return;
    *side = Vec3_Normalize(*side);
    *up = Vec3_Normalize(Vec3_Cross(axis, *side));
}

// Puts a blob in the next slot and gives the slot, or -1 when that slot's blob hasn't ended.
int32_t AddBlob(FxBlobs* blobs, const Vec4* position, const Vec4* velocity, float gravity, float bounce,
                float minSpeed, float size, float time, float duration, int32_t collide, uint8_t head)
{
    if (blobs->keepsLiveBlobs == 1 && blobs->corners[blobs->nextSlot * 4].endTime > time)
        return -1;
    const float end = time + duration;
    if (end > blobs->lastEndTime)
        blobs->lastEndTime = end;

    const uint32_t slot = blobs->nextSlot;
    const FxBlobCorner corner{{position->x, position->y, position->z}, size, {0}, time, end};
    FxBlobCorner* const corners = &blobs->corners[slot * 4];
    for (int32_t i = 0; i < 4; ++i)
        corners[i] = corner;
    for (int32_t i = 0; i < 4; ++i)
        VertexFloatsToHalves(corners[i].corner, kCorners[i]);

    FxBlob& blob = blobs->blobs[slot];
    blob.position[0] = position->x;
    blob.launchPosition[0] = blob.position[0];
    blob.position[1] = position->y;
    blob.launchPosition[1] = blob.position[1];
    blob.position[2] = position->z;
    blob.launchPosition[2] = blob.position[2];
    blob.velocity[0] = velocity->x;
    blob.velocity[1] = velocity->y;
    blob.velocity[2] = velocity->z;
    blob.gravity = gravity;
    blob.bounce = bounce;
    blob.minBounceSpeed = minSpeed;
    blob.size = size;
    blob.launchTime = time;
    blob.collides = collide;
    blobs->isTrailHead[slot] = head;
    if (++blobs->nextSlot == blobs->slotCount)
        blobs->nextSlot = 0;
    return static_cast<int32_t>(slot);
}

void SetBlobSize(FxBlobs* blobs, int32_t slot, float size)
{
    if (slot == -1)
        return;
    FxBlobCorner* const corners = &blobs->corners[slot * 4];
    for (int32_t i = 0; i < 4; ++i)
        corners[i].size = size;
    blobs->blobs[slot].size = size;
}

// Moves the blob's corners and gives where they were.
Vec4 MoveBlob(FxBlobs* blobs, int32_t slot, const Vec4& position)
{
    FxBlobCorner* const corners = &blobs->corners[slot * 4];
    const Vec4 old{corners[0].position[0], corners[0].position[1], corners[0].position[2], 0.0f};
    for (int32_t i = 0; i < 4; ++i)
    {
        corners[i].position[0] = position.x;
        corners[i].position[1] = position.y;
        corners[i].position[2] = position.z;
    }
    return old;
}

// Pulls the trail's followers after its head, each smaller than the last; they hide while the head barely moves.
void FollowHead(FxBlobs* blobs, FxBlobTrail* trail, float scale)
{
    const float headSize = trail->headSize;
    const float pull = headSize * scale * -0.6f;
    const float reach = headSize * 0.4f;
    const FxBlobCorner& head = blobs->corners[trail->slots[0] * 4];
    const Vec4 headPosition{head.position[0], head.position[1], head.position[2], 0.0f};
    Vec4 lead = Scale(Sub(headPosition, trail->lastHeadPosition), pull);
    const float lengthSq = Dot3(lead, lead);
    float length = lengthSq == 0.0f ? 0.0f : std::sqrt(lengthSq);
    if (length > reach)
    {
        lead = Scale(lead, reach / length);
        length = reach;
    }
    const float size = headSize - length;
    trail->lastHeadPosition = headPosition;

    uint32_t followed = 0;
    if (length <= size * 0.05f)
    {
        for (int32_t k = 1; k < 7; ++k)
            SetBlobSize(blobs, trail->slots[k], 0.0f);
    }
    else
    {
        Vec4 position = Add(headPosition, lead);
        Vec4 last{};
        int32_t k = 1;
        for (; k < 7; ++k)
        {
            const int32_t slot = trail->slots[k];
            if (slot == -1 || (k >= 2 && trail->updateCount <= static_cast<uint32_t>(k - 2)))
                break;
            if (k >= 2)
                position = Add(Scale(Sub(position, last), pull * kFollowScale[k - 1]), position);
            last = MoveBlob(blobs, slot, position);
            SetBlobSize(blobs, slot, size * kFollowScale[k]);
        }
        for (; k < 7; ++k)
            SetBlobSize(blobs, trail->slots[k], 0.0f);
        followed = trail->updateCount + 1;
    }
    trail->updateCount = followed;
    SetBlobSize(blobs, trail->slots[0], size);
}

D3DVertexShader* VertexShader(const AssetId* id)
{
    void* const microcode = Asset_Get(id, 0);
    D3DVertexShader* const shader = D3DDevice_CreateVertexShader(microcode);
    Asset_Release(microcode);
    return shader;
}

D3DPixelShader* PixelShader(const AssetId* id)
{
    void* const microcode = Asset_Get(id, 0);
    D3DPixelShader* const shader = D3DDevice_CreatePixelShader(microcode);
    Asset_Release(microcode);
    return shader;
}

// depthStencil's bit 1 follows depthEnabled only while depthStencilSurface is set.
void SetDepthTest(D3DDevice* device, uint32_t value)
{
    device->depthEnabled = value;
    device->depthStencil = (device->depthStencil & ~2u) | (((device->depthStencilSurface ? value : 0) & 1) << 1);
    device->dirtyStates |= 0x20800;
}

// depthStencil's bit 0 follows stencilEnabled only while depthStencilSurface is set.
void SetStencilTest(D3DDevice* device, uint32_t value)
{
    device->stencilEnabled = value;
    device->depthStencil = (device->depthStencil & ~1u) | ((device->depthStencilSurface ? value : 0) & 1);
    device->dirtyStates |= 0x20800;
}

// colourWriteMasks's low 4 bits follow colourWriteMask only while renderTarget is set.
void SetColourWriteEnable(D3DDevice* device, uint32_t value)
{
    device->colourWriteMask = value;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | ((device->renderTarget ? value : 0u) & 0xF);
    device->dirtyStates |= 1ull << 37;
}

void SetStencilFunctionOrPassOp(D3DDevice* device, uint32_t shift, uint32_t value)
{
    device->depthStencil = (device->depthStencil & ~(7u << shift)) | ((value & 7) << shift);
    device->dirtyStates |= 0x800;
}

void SetAlphaTest(D3DDevice* device, uint32_t bit)
{
    device->alphaTest = (device->alphaTest & ~8u) | ((bit & 1) << 3);
    device->dirtyStates |= 0x40200;
}

// The Xbox writes the byte at 0x2903 minus shift / 8.
void SetStencilByteAtShift(D3DDevice* device, uint32_t shift, uint32_t value)
{
    device->stencilMasks = (device->stencilMasks & ~(0xFFu << shift)) | ((value & 0xFF) << shift);
    device->dirtyStates |= 0x10000000;
}

// Sets the 3-bit fields at bits 10 and 13 of the sampler's fetch word 0, dirtying the sampler after each.
void SetSamplerAddressModes(D3DDevice* device, uint32_t sampler, uint32_t first, uint32_t second)
{
    const uint64_t dirty = (1ull << 63) >> (sampler + 32);
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~0x1C00u) | ((first & 7) << 10);
    device->dirtyFetchConstants |= dirty;
    fetch = (fetch & ~0xE000u) | ((second & 7) << 13);
    device->dirtyFetchConstants |= dirty;
}
} // namespace

// 0x822FA468. Takes the effect's place and axis, starts its sound, and tints the blob set when given a colour.
FxBlobsEffectInstance::FxBlobsEffectInstance(Effect* effect, FxBlobsInstance* instance, const FxBlobsEffectAsset* asset, float time,
                             const uint8_t* colour, GameWorld* world)
{
    ownerWorld = world;
    lastSpawnTime = time;
    blobsInstance = instance;
    blobsAsset = asset;
    ownerEffect = effect;
    blobType = asset->blobType;
    spawnInterval = 1.0f / asset->spawnRate;
    needsPlacement = 1;
    currentPosition = effect->position;
    axis = effect->axis;
    upAxis = Vec4{};
    Basis(axis, &sideAxis, &upAxis);
    if (Audio_CueExists(asset->soundCue))
    {
        hasSound = 1;
        sound.emitter = nullptr;
        sound.source = -1;
        sound.workspace = 0xFFFFFFFF;
        if (effect->isActive)
            AudioEmitter_PlayCue(&world->audioWorkspace, &sound, &asset->soundCue, nullptr, 4, &effect->placedPosition, &effect->placedAxis,
                                 1.0f);
    }
    else
    {
        hasSound = 0;
    }
    if (colour)
    {
        FxBlobs* const blobs = instance->blobSet;
        blobs->colour[0] = colour[0] * kByteScale;
        blobs->colour[1] = colour[1] * kByteScale;
        blobs->colour[2] = colour[2] * kByteScale;
    }
    if (instance->blobSet)
        ++instance->blobSet->instanceCount;
}

// 0x822FA6E0 is the deleting form: the destructor and Mem_Free.
// 0x822FA738
FxBlobsEffectInstance::~FxBlobsEffectInstance()
{
    if (hasSound)
        AudioEmitter_Release(&sound, true, 0);
    if (blobsInstance && blobsInstance->blobSet && blobsInstance->blobSet->instanceCount)
        --blobsInstance->blobSet->instanceCount;
}

// 0x822FA7B8. Spawns the blobs due since the last spawn, spread along the effect's path, then keeps its sound with it.
void FxBlobsEffectInstance::Update(float time)
{
    Effect* effect = ownerEffect;
    if (!effect->isActive && hasSound && AudioEmitter_IsPlaying(&sound))
        AudioEmitter_Release(&sound, true, 0);
    for (int32_t i = 0; i < 2; ++i)
    {
        const ViewportView& view = g_viewportViews[i];
        const Matrix44& matrix = view.isActive ? view.view : g_viewMatrix;
        const Vec4 point = TransformPoint(matrix, ownerEffect->placedPosition);
        cameraDistanceSquared[i] = Dot3(point, point);
    }

    effect = ownerEffect;
    const FxBlobsEffectAsset* asset = blobsAsset;
    if ((!effect->wasPlaced && !effect->skipsPlacement) || asset->spawnRate == 0.0f || !effect->isActive)
    {
        needsPlacement = 1;
        lastSpawnTime = time;
        return;
    }
    if (needsPlacement)
    {
        needsPlacement = 0;
        lastPosition = effect->placedPosition;
        lastSpawnTime = time;
        return;
    }

    const float elapsed = time - lastSpawnTime;
    float wanted = asset->spawnRate;
    if (!asset->isBurst)
        wanted *= elapsed;
    const int32_t whole = static_cast<int32_t>(wanted);
    const uint32_t count = static_cast<uint32_t>(static_cast<float>(whole) > wanted ? whole - 1 : whole);
    const float advance = spawnInterval * static_cast<float>(count);
    if (!count)
        return;

    currentPosition = effect->placedPosition;
    axis = effect->placedAxis;
    Basis(axis, &sideAxis, &upAxis);
    const Vec4 moved = Sub(currentPosition, lastPosition);
    lastPosition = currentPosition;
    const Vec4 step = Scale(moved, 1.0f / static_cast<float>(count));
    Vec4 motion = moved;
    if (asset->inheritsMotion && elapsed > 0.0f)
        motion = Scale(motion, 1.0f / (elapsed * kMotionScale));

    const float spawnTime = time - elapsed;
    for (uint32_t i = 0; i < count; ++i)
    {
        asset = blobsAsset;
        const float offsetZ = RandomRange(asset->offsetMin[2], asset->offsetMax[2]);
        const float offsetY = RandomRange(asset->offsetMin[1], asset->offsetMax[1]);
        const float offsetX = RandomRange(asset->offsetMin[0], asset->offsetMax[0]);
        const float velocityZ = RandomRange(asset->velocityMin[2], asset->velocityMax[2]);
        const float velocityY = RandomRange(asset->velocityMin[1], asset->velocityMax[1]);
        const float velocityX = RandomRange(asset->velocityMin[0], asset->velocityMax[0]);
        const float index = static_cast<float>(i);
        Vec4 position = Add(Scale(step, index), Add(lastPosition, Vec4{offsetX, offsetY, offsetZ, 0.0f}));
        Vec4 velocity = Add(Scale(axis, velocityZ), Add(Scale(upAxis, velocityY), Scale(sideAxis, velocityX)));
        if (asset->inheritsMotion && elapsed > 0.0f)
            velocity = Add(velocity, motion);
        const float duration = RandomRange(asset->durationMin, asset->durationMax);
        position = Add(Scale(velocity, index * spawnInterval), position);
        const float size = RandomRange(asset->sizeMin, asset->sizeMax);
        FxBlobs_SpawnBlob(blobsInstance, &position, &velocity, asset->gravity, asset->bounce, asset->minBounceSpeed, size, spawnTime,
                          duration, asset->blobsCollide);
    }

    lastSpawnTime += advance;
    if (hasSound)
    {
        if (!AudioEmitter_IsPlaying(&sound))
            AudioEmitter_PlayCue(&ownerWorld->audioWorkspace, &sound, &blobsAsset->soundCue, nullptr, 4, &ownerEffect->placedPosition, &ownerEffect->placedAxis,
                                 1.0f);
        AudioEmitter_SetPosition(&sound, &ownerEffect->placedPosition);
        Audio_SetSoundDirection(sound.emitter, &ownerEffect->placedAxis.x);
    }
    if (blobsAsset->isBurst)
        ownerEffect->isFinished = 1;
}

// 0x822FAF28. A trail's head and six followers in the next slots; the trail goes first on the instance's list.
void FxBlobs_SpawnBlob(FxBlobsInstance* instance, const Vec4* position, const Vec4* velocity, float gravity,
                       float bounce, float minSpeed, float size, float time, float duration, int32_t collide)
{
    auto* const trail = static_cast<FxBlobTrail*>(Mem_Alloc(sizeof(FxBlobTrail)));
    trail->spawnTime = time;
    trail->duration = duration;
    trail->headSize = size;
    for (int32_t i = 0; i < 7; ++i)
        trail->slots[i] = AddBlob(instance->blobSet, position, velocity, gravity, bounce, minSpeed, size, time,
                                  duration, i == 0 ? collide : 0, i == 0 ? 1 : 0);
    trail->lastHeadPosition = *position;
    trail->updateCount = 0;
    trail->next = instance->firstTrail;
    instance->firstTrail = trail;
}

// 0x822FC3B0. The pull scales down for steps longer than a 30th.
void FxBlobsInstance_UpdateBlobs(FxBlobsInstance* instance, float time, float step)
{
    const float scale = step < kFrameStep ? 1.0f : kFrameStep / step;
    FxBlobTrail* previous = nullptr;
    for (FxBlobTrail* trail = instance->firstTrail; trail;)
    {
        if (time - trail->spawnTime > trail->duration)
        {
            FxBlobTrail* const next = trail->next;
            if (previous)
                previous->next = next;
            else
                instance->firstTrail = next;
            Mem_Free(trail);
            trail = next;
            continue;
        }
        if (trail->slots[0] != -1)
            FollowHead(instance->blobSet, trail, scale);
        previous = trail;
        trail = trail->next;
    }
}

// 0x822FD240. Leaves the blob sets to the world.
FxBlobsSystem::~FxBlobsSystem()
{
    typeInstances[0] = nullptr;
    typeInstances[1] = nullptr;
    typeInstances[2] = nullptr;
    for (Node* node = firstNode; node;)
    {
        if (node->instance)
        {
            delete node->instance;
            node->instance = nullptr;
        }
        Node* const next = node->next;
        Mem_Free(node);
        node = next;
    }
    firstNode = nullptr;
}

// 0x822FD1E8, FxBlobsSystem's deleting destructor: the body above, then Mem_Free.

// 0x822FD2D0. The first effect of a type makes the type's blob set; none without a world.
EffectInstance* FxBlobsSystem::CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void*)
{
    const auto* const params = static_cast<const FxBlobsEffectAsset*>(asset);
    if (!typeInstances[params->blobType])
    {
        if (!ownerWorld)
            return nullptr;
        typeInstances[params->blobType] = FxBlobsManager_AddInstance(&ownerWorld->blobsManager, manager, params->blobType, params->slotCount);
    }
    auto* const node = static_cast<Node*>(Mem_Alloc(sizeof(Node)));
    node->instance = new FxBlobsEffectInstance(effect, typeInstances[params->blobType], params, time,
                                    reinterpret_cast<const uint8_t*>(id), ownerWorld);
    node->next = firstNode;
    firstNode = node;
    return node->instance;
}

// 0x822FD3B8. A blob set nobody spawns into draws while its blobs last; a near enough instance draws its set too.
void FxBlobsSystem::Update(GameWorld*, float time)
{
    for (FxBlobsInstance* instance : typeInstances)
    {
        if (!instance || !instance->blobSet)
            continue;
        FxBlobs* const blobs = instance->blobSet;
        const uint8_t draw = !(time > blobs->lastEndTime || blobs->instanceCount);
        blobs->drawnInViewport[0] = draw;
        blobs->drawnInViewport[1] = draw;
    }
    for (Node* node = firstNode; node;)
    {
        auto* const instance = static_cast<FxBlobsEffectInstance*>(node->instance);
        Effect* const effect = instance->ownerEffect;
        if (effect->heldByModel || effect->heldBySpawner || !effect->isFinished)
        {
            instance->Update(time);
            for (int32_t i = 0; i < 2; ++i)
            {
                if (instance->cameraDistanceSquared[i] < kNearCamera)
                    typeInstances[instance->blobType]->blobSet->drawnInViewport[i] = 1;
            }
            node = node->next;
        }
        else
        {
            FxBlobs* const blobs = typeInstances[instance->blobType]->blobSet;
            if (time <= blobs->lastEndTime && blobs->instanceCount == 1)
            {
                blobs->drawnInViewport[0] = 1;
                blobs->drawnInViewport[1] = 1;
            }
            Node* const next = node->next;
            EffectManager_RemoveEffect(manager, effect);
            node = next;
        }
    }
}

// 0x822FD590. Moves the blobs of each set still live, then the trails of every instance.
void FxBlobsSystem::StepAfterPhysics(float time, float step, GameWorld* world)
{
    for (FxBlobSetEntry* entry = world->blobsManager.sets; entry; entry = entry->next)
    {
        if (time <= entry->blobSet->lastEndTime)
            FxBlobs_MoveBlobs(entry->blobSet, world, time);
    }
    for (FxBlobsInstanceEntry* node = world->blobsManager.instances; node; node = node->next)
        FxBlobsInstance_UpdateBlobs(node->instance, time, step);
}

// 0x822FD630
void FxBlobsSystem::ReleaseUnused(float time)
{
    if (!ownerWorld)
        return;
    for (FxBlobsInstance*& instance : typeInstances)
    {
        if (instance &&
            (!instance->blobSet || (time > instance->blobSet->lastEndTime && !instance->blobSet->instanceCount)))
        {
            FxBlobsManager_RemoveInstance(&ownerWorld->blobsManager, instance);
            instance = nullptr;
        }
    }
}

// 0x822FD6D0. A matching entry with no set is replaced by the new one, which the Xbox links in after the entry
// before it.
FxBlobsInstance* FxBlobsManager_AddInstance(FxBlobsManager* manager, const EffectManager* effects, uint32_t type,
                                            uint32_t count)
{
    if (type > 2)
        return nullptr;
    FxBlobSetEntry* previous = nullptr;
    FxBlobs* blobs = nullptr;
    for (FxBlobSetEntry* entry = manager->sets; entry; entry = entry->next)
    {
        if (entry->type == type)
        {
            blobs = entry->blobSet;
            break;
        }
        previous = entry;
    }
    if (!blobs)
    {
        blobs = FxBlobs_Create(type ? kBlobTypeColours[type] : effects->blobColour, count);
        auto* const entry = static_cast<FxBlobSetEntry*>(Mem_Alloc(sizeof(FxBlobSetEntry)));
        if (previous)
            previous->next = entry;
        else
            manager->sets = entry;
        entry->blobSet = blobs;
        entry->type = type;
        entry->next = nullptr;
    }

    auto* const instance = static_cast<FxBlobsInstance*>(Mem_Alloc(sizeof(FxBlobsInstance)));
    instance->blobSet = blobs;
    instance->firstTrail = nullptr;
    FxBlobsInstanceEntry** link = &manager->instances;
    while (*link)
        link = &(*link)->next;
    auto* const node = static_cast<FxBlobsInstanceEntry*>(Mem_Alloc(sizeof(FxBlobsInstanceEntry)));
    *link = node;
    node->instance = instance;
    node->next = nullptr;
    return instance;
}

// 0x822FD828. Destroys the instance's blob set, whoever else shares it, then the instance and its trails.
void FxBlobsManager_RemoveInstance(FxBlobsManager* manager, FxBlobsInstance* instance)
{
    if (instance->blobSet)
    {
        FxBlobSetEntry* previous = nullptr;
        for (FxBlobSetEntry* entry = manager->sets; entry; entry = entry->next)
        {
            if (entry->blobSet == instance->blobSet)
            {
                if (previous)
                    previous->next = entry->next;
                else
                    manager->sets = entry->next;
                FxBlobs_Destroy(entry->blobSet);
                entry->blobSet = nullptr;
                Mem_Free(entry);
                break;
            }
            previous = entry;
        }
    }

    FxBlobsInstanceEntry* previous = nullptr;
    for (FxBlobsInstanceEntry* node = manager->instances; node; node = node->next)
    {
        if (node->instance == instance)
        {
            if (previous)
                previous->next = node->next;
            else
                manager->instances = node->next;
            for (FxBlobTrail* trail = instance->firstTrail; trail;)
            {
                FxBlobTrail* const next = trail->next;
                Mem_Free(trail);
                trail = next;
            }
            instance->firstTrail = nullptr;
            Mem_Free(instance);
            node->instance = nullptr;
            Mem_Free(node);
            return;
        }
        previous = node;
    }
}

namespace
{
// The set's own target and the texture over the large buffer, both as large as the screen.
void FitScreenTarget(FxBlobs* blobs)
{
    const uint32_t width = g_displaySettings.width;
    const uint32_t height = g_displaySettings.height;
    Display_FitTarget(&blobs->screenTarget, kSurfaceFormat, EdramTiles(width, height, kEdramFormat, 0));
    D3DTexture header;
    std::memcpy(blobs->screenTexture, PostProcess_LargeBufferTexture(&header, width, height, kTextureFormat, 0, nullptr),
                sizeof(blobs->screenTexture));
}
} // namespace

// 0x822FD930. A failed surface leaks the slot flags on the Xbox.
FxBlobs* FxBlobs_Create(uint32_t colour, uint32_t count)
{
    if (!count)
        return nullptr;
    auto* const blobs = static_cast<FxBlobs*>(Mem_AllocZeroed(sizeof(FxBlobs)));
    if (!blobs)
        return nullptr;
    blobs->keepsLiveBlobs = 1;
    blobs->blobs = static_cast<FxBlob*>(Mem_AllocZeroed(sizeof(FxBlob) * count));
    if (!blobs->blobs)
    {
        Mem_Free(blobs);
        return nullptr;
    }
    blobs->isTrailHead = static_cast<uint8_t*>(Mem_AllocZeroed(count));
    if (!blobs->isTrailHead)
    {
        Mem_Free(blobs->blobs);
        Mem_Free(blobs);
        return nullptr;
    }

    FitScreenTarget(blobs);
    if (!blobs->screenTarget)
    {
        Mem_Free(blobs->blobs);
        Mem_Free(blobs);
        return nullptr;
    }

    blobs->slotCount = count <= kMaxBlobs ? count : kMaxBlobs;
    blobs->vertexBuffer = D3DDevice_CreateVertexBuffer(sizeof(FxBlobCorner) * 4 * blobs->slotCount, 0, 0);
    if (!blobs->vertexBuffer)
    {
        D3DResource_Release(blobs->screenTarget);
        Mem_Free(blobs->blobs);
        Mem_Free(blobs);
        return nullptr;
    }
    const uint32_t base = Caff_Address(blobs->vertexBuffer->data);
    blobs->corners = static_cast<FxBlobCorner*>(
        D3DResource_Lock(blobs->vertexBuffer, 10, 0, base, 0, base, blobs->vertexBuffer->size, 0, kLockFlags));
    std::memset(blobs->corners, 0, sizeof(FxBlobCorner) * 4 * blobs->slotCount);
    D3DResource_Unlock(blobs->vertexBuffer, Caff_Address(blobs->vertexBuffer->data), 0);

    D3DVertexDeclaration* const ball = D3DDevice_CreateVertexDeclaration(kBallElements);
    D3DVertexDeclaration* const screen = D3DDevice_CreateVertexDeclaration(kScreenElements);
    AssetId ids[6];
    NamedAssets_Find("fxBlobsVertexShaderBall", &ids[0]);
    NamedAssets_Find("fxBlobsPixelShaderBall", &ids[1]);
    NamedAssets_Find("fxBlobsRestoreVertexShader", &ids[2]);
    NamedAssets_Find("fxBlobsRestorePixelShader", &ids[3]);
    NamedAssets_Find("fxBlobsCombineVertexShader", &ids[4]);
    NamedAssets_Find("fxBlobsCombinePixelShader", &ids[5]);
    blobs->ballVertexShader = VertexShader(&ids[0]);
    blobs->ballPixelShader = PixelShader(&ids[1]);
    blobs->restoreVertexShader = VertexShader(&ids[2]);
    blobs->restorePixelShader = PixelShader(&ids[3]);
    blobs->combineVertexShader = VertexShader(&ids[4]);
    blobs->combinePixelShader = PixelShader(&ids[5]);
    const uint32_t ballStride[1] = {sizeof(FxBlobCorner)};
    const uint32_t screenStride[1] = {16};
    D3DVertexShader_Bind(blobs->ballVertexShader, ball, ballStride);
    D3DVertexShader_Bind(blobs->restoreVertexShader, screen, screenStride);
    D3DVertexShader_Bind(blobs->combineVertexShader, screen, screenStride);
    D3DResource_Release(ball);
    D3DResource_Release(screen);

    blobs->nextSlot = 0;
    blobs->unk1C = 1.0f;
    blobs->unk20 = 3.0f;
    blobs->unk18 = 0.5f;
    blobs->unk24 = 5.0f;
    blobs->colour[0] = static_cast<float>(colour >> 24) * kByteScale;
    blobs->colour[1] = static_cast<float>((colour >> 16) & 0xFF) * kByteScale;
    blobs->colour[2] = static_cast<float>((colour >> 8) & 0xFF) * kByteScale;
    blobs->colour[3] = static_cast<float>(colour & 0xFF) * kByteScale;
    blobs->drawnInViewport[0] = 1;
    blobs->drawnInViewport[1] = 1;
    return blobs;
}

// 0x822FDE28
void FxBlobs_Destroy(FxBlobs* blobs)
{
    if (blobs->combinePixelShader)
        Resource_UnbindPixelShaderAndRelease(&blobs->combinePixelShader);
    if (blobs->combineVertexShader)
        Resource_UnbindVertexShaderAndRelease(&blobs->combineVertexShader);
    if (blobs->restorePixelShader)
        Resource_UnbindPixelShaderAndRelease(&blobs->restorePixelShader);
    if (blobs->restoreVertexShader)
        Resource_UnbindVertexShaderAndRelease(&blobs->restoreVertexShader);
    if (blobs->ballPixelShader)
        Resource_UnbindPixelShaderAndRelease(&blobs->ballPixelShader);
    if (blobs->ballVertexShader)
        Resource_UnbindVertexShaderAndRelease(&blobs->ballVertexShader);
    if (blobs->vertexBuffer)
    {
        D3DResource_Release(blobs->vertexBuffer);
        blobs->vertexBuffer = nullptr;
    }
    if (blobs->screenTarget)
    {
        D3DResource_Release(blobs->screenTarget);
        blobs->screenTarget = nullptr;
    }
    blobs->corners = nullptr;
    if (blobs->blobs)
    {
        Mem_Free(blobs->blobs);
        blobs->blobs = nullptr;
    }
    if (blobs->isTrailHead)
        Mem_Free(blobs->isTrailHead);
    D3DDevice_SetTexture(g_device, 0, nullptr, 0x80000000);
    Mem_Free(blobs);
}

// 0x822FECD0. The balls' vertex constants: the view-projection's columns 0, 1 and 3 about the view's column 2, then
// the projection's columns 0 and 1, its z terms, the time, 0.7 and its w terms. The Xbox leaves the last two unset.
Vec4* FxBlobs_FillVertexConstants(Vec4* out, float time, int32_t viewport)
{
    const ViewportView& slot = g_viewportViews[viewport];
    const Matrix44& view = slot.isActive ? slot.view : g_viewMatrix;
    const Matrix44& projection = slot.isActive ? slot.projection : g_projectionMatrix;
    const Matrix44 viewProjection = Matrix44_Transpose(Matrix44_Multiply(view, projection));
    const Matrix44 projectionColumns = Matrix44_Transpose(projection);
    out[0] = viewProjection.r[0];
    out[1] = viewProjection.r[1];
    out[2] = Vec4{view.r[0].z, view.r[1].z, view.r[2].z, view.r[3].z};
    out[3] = viewProjection.r[3];
    out[4] = projectionColumns.r[0];
    out[5] = projectionColumns.r[1];
    out[6] = Vec4{projection.r[2].z, projection.r[3].z, time, 0.7f};
    out[7].x = projection.r[2].w;
    out[7].y = projection.r[3].w;
    return out;
}

// 0x822FDF48. Draws the set's balls into its own target over a cleared copy of the viewport, then restores the scene
// under them where they cover it and combines them over it.
void FxBlobs_Render(FxBlobs* blobs, float time, uint32_t viewport)
{
    constexpr uint32_t kQuadList = 13;
    constexpr uint32_t kRectList = 8;
    constexpr uint32_t kClearTarget = 0x100;
    // unk_82D9B090: the screen's corners and texture coordinates as a rectangle list.
    constexpr float kScreen[3][4] = {{-1.0f, 1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 0.0f}, {-1.0f, -1.0f, 0.0f, 1.0f}};
    constexpr Vec4 kClearColour{0.0f, 0.0f, 0.0f, 0.0f}; // unk_82000FE0
    FitScreenTarget(blobs);
    auto* const blobTexture = reinterpret_cast<D3DTexture*>(blobs->screenTexture);
    D3DTexture* const scene = PostProcess_GetCurrentViewportCopy(static_cast<int32_t>(viewport));

    D3DDevice* device = g_device;
    D3DSurface* const target = device->renderTarget;
    D3DViewport saved;
    saved.x = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[0]));
    saved.y = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[1]));
    saved.width = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[2]));
    saved.height = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[3]));
    saved.minZ = device->viewport[4];
    saved.maxZ = device->viewport[5];
    if (target)
        D3DResource_AddRef(target);
    const D3DRect source{static_cast<int32_t>(saved.x), static_cast<int32_t>(saved.y),
                         static_cast<int32_t>(saved.width + saved.x), static_cast<int32_t>(saved.height + saved.y)};
    D3DDevice_Resolve(g_device, kClearTarget, &source, scene, nullptr, 0, 0, &kClearColour.x, 1.0f, 0,
                      nullptr);
    D3DDevice_SetRenderTarget(g_device, 0, blobs->screenTarget);
    D3DDevice_SetViewport(g_device, &saved);
    device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;

    // The balls.
    D3DDevice_SetVertexShader(g_device, blobs->ballVertexShader);
    D3DDevice_SetPixelShader(g_device, blobs->ballPixelShader);
    device = g_device;
    const uint32_t savedBit31 = device->blendEnable >> 31;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const uint32_t savedDepthWrite = (device->depthStencil >> 2) & 1;
    const uint32_t savedDepthTest = device->depthEnabled;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    D3DDevice_SetDestBlend(g_device, 1);
    D3DDevice_SetSrcBlend(g_device, 1);
    device = g_device;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    SetStencilTest(g_device, 1);
    SetStencilFunctionOrPassOp(g_device, 14, 2);
    device = g_device;
    device->depthStencil |= 0x700;
    device->dirtyStates |= 0x800;
    SetStencilByteAtShift(g_device, 0, 16);
    SetStencilByteAtShift(g_device, 16, 16);
    device = g_device;
    device->hiStencil &= ~8u;
    device->dirtyStates |= 0x100;
    device->hiStencil |= 4;
    device->dirtyStates |= 0x100;
    device->hiStencil |= 0x20;
    device->dirtyStates |= 0x100;
    device->hiStencil = (device->hiStencil & ~0xFF00u) | (16u << 8);
    device->dirtyStates |= 0x100;
    Vec4 vertexConstants[8];
    FxBlobs_FillVertexConstants(vertexConstants, time, static_cast<int32_t>(viewport));
    D3DDevice_SetVertexShaderConstantF(g_device, 192, &vertexConstants[0].x, 8, 0xC000);

    // Pixel constants 192 to 194: the colour, then a weight and the viewport as shares of the screen.
    device = g_device;
    device->pixelConstant192[0] = blobs->colour[0];
    device->pixelConstant192[1] = blobs->colour[1];
    device->pixelConstant192[2] = blobs->colour[2];
    device->pixelConstant192[3] = blobs->colour[3];
    device->dirtyPixelConstants |= 0x8000;
    const auto screenWidth = static_cast<float>(g_displaySettings.width);
    const auto screenHeight = static_cast<float>(g_displaySettings.height);
    const float shares[8] = {0.10798194f, 0.0f, 0.0f, 0.0f, // flt_8210A394
                             static_cast<float>(saved.x) / screenWidth, static_cast<float>(saved.y) / screenHeight,
                             static_cast<float>(saved.width) / screenWidth,
                             static_cast<float>(saved.height) / screenHeight};
    D3DDevice_SetPixelShaderConstantF(g_device, 193, shares, 2, 0x8000);
    D3DDevice_SetStreamSource(g_device, 0, blobs->vertexBuffer, 0, 0, 1);
    D3DDevice_DrawVertices(g_device, kQuadList, 0, blobs->slotCount * 4);

    // Back to the scene; the Xbox releases the saved target even when there was none.
    const uint32_t destPoint[2] = {saved.x, saved.y};
    D3DDevice_Resolve(g_device, 0, &source, blobTexture, destPoint, 0, 0, nullptr, 1.0f, 0, nullptr);
    D3DDevice_SetRenderTarget(g_device, 0, target);
    D3DDevice_SetViewport(g_device, &saved);
    D3DResource_Release(target);

    // The scene restored where the balls don't cover it.
    SetDepthTest(g_device, 0);
    D3DDevice_SetAlphaBlendEnable(g_device, 0);
    SetAlphaTest(g_device, 0);
    D3DDevice_SetDestBlend(g_device, 7);
    D3DDevice_SetSrcBlend(g_device, 6);
    SetStencilTest(g_device, 0);
    device = g_device;
    device->hiStencil &= ~4u;
    device->dirtyStates |= 0x100;
    D3DDevice_SetVertexShader(g_device, blobs->restoreVertexShader);
    D3DDevice_SetPixelShader(g_device, blobs->restorePixelShader);
    D3DDevice_SetTexture(g_device, 0, scene, 0x80000000);
    SetSamplerAddressModes(g_device, 0, 2, 2);
    D3DDevice_DrawVerticesUP(g_device, kRectList, 3, kScreen, sizeof(kScreen[0]));

    // The balls combined over the scene.
    SetStencilTest(g_device, 1);
    device = g_device;
    device->depthStencil &= ~0x1C000u;
    device->dirtyStates |= 0x800;
    SetStencilByteAtShift(g_device, 0, 16);
    SetStencilByteAtShift(g_device, 8, 16);
    SetStencilFunctionOrPassOp(g_device, 8, 2);
    device = g_device;
    device->hiStencil |= 8;
    device->dirtyStates |= 0x100;
    D3DDevice_SetVertexShader(g_device, blobs->combineVertexShader);
    D3DDevice_SetPixelShader(g_device, blobs->combinePixelShader);
    D3DDevice_SetTexture(g_device, 0, blobTexture, 0x80000000);
    D3DDevice_SetTexture(g_device, 1, scene, 0x40000000);
    SetSamplerAddressModes(g_device, 1, 2, 2);
    D3DDevice_InvalidateConstants(g_device);
    SetColourWriteEnable(g_device, 7);
    D3DDevice_DrawVerticesUP(g_device, kRectList, 3, kScreen, sizeof(kScreen[0]));
    SetColourWriteEnable(g_device, 15);

    SetStencilTest(g_device, 0);
    device = g_device;
    device->hiStencil &= ~8u;
    device->dirtyStates |= 0x100;
    D3DDevice_SetAlphaBlendEnable(g_device, savedBit31);
    device = g_device;
    device->rasterMode = (device->rasterMode & ~7u) | savedCullMode;
    device->dirtyStates |= 0x40;
    SetDepthTest(g_device, savedDepthTest);
    device = g_device;
    device->depthStencil = (device->depthStencil & ~4u) | (savedDepthWrite << 2);
    device->dirtyStates |= 0x800;
}

// 0x822FE810. A colliding blob that hits something tells the object, then bounces off with what speed it keeps,
// restarting its fall from there.
void FxBlobs_MoveBlobs(FxBlobs* blobs, GameWorld* world, float time)
{
    WorldQuery* const query = WorldQueries_ClaimQuery(world->queries);
    query->collisionLayers = kBlobLayers;
    for (uint32_t i = 0; i < blobs->slotCount; ++i)
    {
        FxBlobCorner* const corners = &blobs->corners[i * 4];
        if (!(corners[0].endTime > time) || !blobs->isTrailHead[i])
            continue;
        FxBlob& blob = blobs->blobs[i];
        const float elapsed = time - blob.launchTime;
        const Vec4 from{blob.position[0], blob.position[1], blob.position[2], 0.0f};
        const Vec4 moved{blob.velocity[0] * elapsed + blob.launchPosition[0], blob.velocity[1] * elapsed + blob.launchPosition[1],
                         blob.velocity[2] * elapsed + blob.launchPosition[2], 0.0f};
        const float fallen = moved.y - blob.gravity * elapsed * elapsed * 0.5f;
        if (blob.collides)
        {
            Vec4 to{moved.x, fallen, moved.z, 0.0f};
            if (WorldQuery_CastRay(query, &from, &to, 0xFFFFFFFF, 0, 0))
            {
                if (query->resultCount > 0)
                {
                    if (auto* const object = static_cast<WorldEntityObject*>(
                            HavokEntity_UserData(query->results[0].body)))
                    {
                        WorldMessageHitByLiquid message;
                        WorldMessage_Init(&message, kObjMsgAvatarHitByLiquid);
                        object->HandleMessage(&message);
                    }
                }
                if (blob.bounce == 0.0f)
                {
                    blob.velocity[2] = 0.0f;
                    blob.velocity[1] = 0.0f;
                    blob.velocity[0] = 0.0f;
                }
                else
                {
                    const Vec4 velocity{blob.velocity[0], blob.velocity[1] - blob.gravity * elapsed, blob.velocity[2], 0.0f};
                    const auto* const hit =
                        reinterpret_cast<const CastHit*>(query->results[0].hits->begin);
                    const Vec4& normal = hit->normal;
                    const float along = Dot3(normal, velocity);
                    const Vec4 bounced = Scale(Sub(velocity, Scale(normal, 2.0f * along)), blob.bounce);
                    const float speedSq = Dot3(bounced, bounced);
                    const float speed = speedSq == 0.0f ? 0.0f : std::sqrt(speedSq);
                    if (speed >= blob.minBounceSpeed)
                    {
                        blob.velocity[0] = bounced.x;
                        blob.velocity[1] = bounced.y;
                        blob.velocity[2] = bounced.z;
                    }
                    else
                    {
                        std::memset(blob.velocity, 0, sizeof(blob.velocity));
                    }
                    to = Add(Scale(normal, kAxisEpsilon), to);
                    blob.launchTime = time;
                }
                blob.launchPosition[0] = to.x;
                blob.launchPosition[1] = to.y;
                blob.launchPosition[2] = to.z;
            }
            blob.position[0] = to.x;
            blob.position[1] = to.y;
            blob.position[2] = to.z;
        }
        else
        {
            blob.position[0] = moved.x;
            blob.position[1] = fallen;
            blob.position[2] = moved.z;
        }
        for (int32_t k = 0; k < 4; ++k)
        {
            corners[k].position[0] = blob.position[0];
            corners[k].position[1] = blob.position[1];
            corners[k].position[2] = blob.position[2];
        }
    }
    query->ignored.count = 0;
    query->ignored.end = query->ignored.data;
    query->world->objectGrid.slotsInUse[query->slot] = 0;
}
