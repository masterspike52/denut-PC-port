#include "game/world_step.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <initializer_list>

#include "core/array.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/memory.h"
#include "game/app.h"
#include "game/asset_handlers.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/game_hooks.h"
#include "game/game_main.h"
#include "game/global_shaders.h"
#include "game/input.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/player_camera.h"
#include "game/post_process.h"
#include "game/script_conditions.h"
#include "game/transitions.h"
#include "game/vertex_word.h"
#include "game/world_path.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "libraries/havok.h"

int32_t g_reverbZonesEnabled = 1;  // 0x82D99170
int32_t g_reverbFollowsCamera = 0; // 0x82D99174

namespace
{
constexpr uint32_t kQuadList = 13;
constexpr uint32_t kMaxTrailVertices = 2000;
constexpr uint32_t kMaxEndVertices = 400;
constexpr uint32_t kMaxSplatVertices = 40;
constexpr float kFadeTime = 1.5f; // trails and splats fade over this before their life ends, and go after it
constexpr float kInvFadeTime = 0.6666667f;

// What the splats are drawn with: a centre, the corner's texcoord, then the splat's turn and size.
struct SplatVertex
{
    float x;
    float y;
    float u;
    float v;
    float angleAndSize[3]; // the splat's angle, width and height
    uint32_t color;
};

// The game's inlined random number: an LCG step, its low 23 bits as a float in [0, 1).
float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// Scales all four lanes by one over the xyz length, as vrsqrtefp does with no zero check.
Vec4 Normalize(const Vec4& v)
{
    const float scale = 1.0f / std::sqrt(Dot3(v, v));
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

Vec4 Cross3(const Vec4& a, const Vec4& b)
{
    return Vec4{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, 0.0f};
}

// The point through the matrix, its w taken as 1.
Vec4 TransformPoint(const Vec4& p, const Matrix44& m)
{
    return Vec4{p.x * m.r[0].x + (p.y * m.r[1].x + (p.z * m.r[2].x + m.r[3].x)),
                p.x * m.r[0].y + (p.y * m.r[1].y + (p.z * m.r[2].y + m.r[3].y)),
                p.x * m.r[0].z + (p.y * m.r[1].z + (p.z * m.r[2].z + m.r[3].z)),
                p.x * m.r[0].w + (p.y * m.r[1].w + (p.z * m.r[2].w + m.r[3].w))};
}

uint64_t SamplerBit(uint32_t sampler)
{
    return (1ull << 63) >> (sampler + 32);
}

// Sets the 3-bit fields at bits 10 and 13 of the sampler's fetch word 0, dirtying the sampler after each.
void SetFetchBits10And13(D3DDevice* device, uint32_t sampler, uint32_t first, uint32_t second)
{
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~0x1C00u) | ((first & 7) << 10);
    device->dirtyFetchConstants |= SamplerBit(sampler);
    fetch = (fetch & ~0xE000u) | ((second & 7) << 13);
    device->dirtyFetchConstants |= SamplerBit(sampler);
}

void SetLow2948(D3DDevice* device, uint32_t value)
{
    device->rasterMode = (device->rasterMode & ~7u) | (value & 7);
    device->dirtyStates |= 0x40;
}

void Clear2E6C(D3DDevice* device)
{
    device->depthEnabled = 0;
    device->depthStencil &= ~2u;
    device->dirtyStates |= 0x20800;
}

void SetDeclaration(D3DDevice* device, D3DVertexDeclaration* declaration)
{
    device->vertexDeclaration = declaration;
    device->dirtyStates |= 0x80000;
}

void SetTextureAsset(D3DDevice* device, uint32_t sampler, const TextureAsset* asset)
{
    D3DTexture* texture;
    TextureResource_D3DTexture(asset, &texture);
    D3DDevice_SetTexture(device, sampler, texture, SamplerBit(sampler));
}

// A trail or splat's opacity: whole until the fade starts, then down to 0 over kFadeTime.
float Fade(float age, float life)
{
    const float start = life - kFadeTime;
    if (age <= start)
        return 1.0f;
    const float fade = -((age - start) * kInvFadeTime - 1.0f);
    return fade >= 0.0f ? fade : 0.0f;
}

uint32_t Alpha(float fade)
{
    const uint32_t alpha = static_cast<uint32_t>(static_cast<int64_t>(fade * 255.0f));
    return alpha > 0xFF ? 0xFF : alpha;
}

bool AnySplats(const ScreenDroplets* droplets)
{
    for (const ScreenDropletSplatList& list : droplets->splatLists)
    {
        if (list.splats)
            return true;
    }
    return false;
}
} // namespace

// 0x823927E0
void World_StepState_helper_823927E0(GameWorld* world)
{
    g_canPumpNetwork = 0;
    if (world->gravityChanged)
    {
        const float scale = world->gravityScale;
        const Vec4& v = world->baseGravity;
        world->gravity = Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
    }
    for (WorldPath* path = world->paths; path;)
    {
        WorldPath* const next = path->next;
        World_StepState_helper_822CFC98(path);
        path = next;
    }

    const Array* const conditions = world->scripts.stacks[world->scripts.stackIndex].conditions;
    if (conditions && !world->holds.holdCounts[1])
    {
        for (uint8_t* entry = conditions->begin; entry < conditions->end; entry += conditions->elementSize)
        {
            auto* const condition = reinterpret_cast<ScriptCondition*>(entry);
            g_scriptConditionTypes[condition->type].update(world, condition);
        }
    }
    World_util_8225F138(&world->scriptRequests);
    World_StepState_helper_821C9910(&world->scriptEvents, world);

    for (int32_t i = 0; i < 2; ++i)
    {
        if (Camera* const camera = g_viewportCameras[i])
        {
            g_currentCamera = camera;
            g_viewIsStale = 1;
            g_projectionIsStale = 1;
            g_hasPixelProjection = 0;
            dword_82E1B6C8 = 1;
            g_viewportIsStale = 1;
            Restart_Begin();
            Viewport_ApplyAspect();
            Restart_Finish();
            g_viewportFrustums[i] = g_cameraFrustum;
        }
        else
        {
            std::memset(&g_viewportFrustums[i], 0, sizeof(g_viewportFrustums[i]));
        }
    }
    if (g_worldHooks.onWorldStep)
        g_worldHooks.onWorldStep(world);

    World_util_8225F138(&world->scriptRequests);
    World_StepState_helper_82221BF0(&world->reverb);
    if (world->screenDroplets)
    {
        const float dt = world->clock.stopTime > 0.0f ? 0.0f : world->clock.timeScale * g_frameTime;
        World_StepState_helper_821BAFF8(world->screenDroplets, dt);
    }
    for (InstancedBodySet* set = world->instancedBodies; set; set = set->next)
        World_StepState_helper_822F9DA0(set);
    static float windFrames = 0.0f; // the wind wanders by random steps, one for each of the Xbox's frames
    for (windFrames += g_frameTime * kXboxFrameRate; windFrames >= 1.0f; windFrames -= 1.0f)
        World_StepState_helper_82260460();

    if (world->padListCount)
    {
        const int32_t frame = static_cast<int32_t>(g_frameCount);
        WorldPadList* const current = World_CurrentPadList(world);
        if (g_worldInputBlockCount && !current->worksUnderMenus)
        {
            WorldPad_ResetChain(current->pad, 0);
        }
        else
        {
            for (WorldPad* pad = current->pad; pad; pad = pad->next)
                pad->sample(pad);
        }
        current->lastFrame = frame;
        for (uint8_t* entry = world->padLists->begin; entry < reinterpret_cast<uint8_t*>(current);
             entry += world->padLists->elementSize)
        {
            auto* const list = reinterpret_cast<WorldPadList*>(entry);
            WorldPad_ResetChain(list->pad, 0);
            list->lastFrame = frame;
        }
    }
    g_canPumpNetwork = 1;
}

// 0x82221BF0
void World_StepState_helper_82221BF0(WorldReverb* block)
{
    block->zoneReverb = 1;
    if (!g_reverbZonesEnabled)
        return;
    if (Entity* const player = Common_util_821F4D38(block->world))
    {
        const Vec4* source = nullptr;
        if (g_reverbFollowsCamera)
        {
            if (player->camera)
                source = &player->camera->camera.position;
        }
        else
        {
            source = &player->position;
        }
        if (source)
        {
            const Vec4 position = *source;
            for (ReverbZoneEntry* entry = InlineArray_Begin<ReverbZoneEntry>(block->zones);
                 entry < InlineArray_End<ReverbZoneEntry>(block->zones); ++entry)
            {
                if (!entry->zone->isDisabled &&
                    World_StepState_helper_822218C8(block, &position, entry->zone, entry->follow))
                {
                    block->zoneReverb = entry->zone->reverb;
                    return;
                }
            }
        }
    }
    block->zoneReverb = block->defaultReverb;
}

// 0x822218C8. A following zone is tested in the space of each frame, placed by the model's first bone.
bool World_StepState_helper_822218C8(const WorldReverb* block, const Vec4* position,
                                     const ReverbZone* zone, const ReverbZoneFollow* follow)
{
    constexpr float kMargin = 0.1f;
    const Vec4 origin{zone->basePosition[0], zone->basePosition[1], zone->basePosition[2], 0.0f};
    const Vec4 axis{zone->axis[0], zone->axis[1], zone->axis[2], 0.0f};
    if (!follow)
        return World_util_8221C380(*position, kMargin, zone->radius, zone->height, origin, axis);

    Matrix44 bone = *Matrix4_GetIdentity();
    ModelInstance* const model = follow->model;
    if (Common_util_82210708(reinterpret_cast<void**>(model)) > 1)
        Class82004438_util_82211A40(&bone, static_cast<const EntityBones*>(model->boneSlots[block->world->frameIndex]), 1);
    bool inside = false;
    const int32_t frames = static_cast<int32_t>(follow->lastFrame - follow->firstFrame) + 1;
    for (int32_t i = 0; i < frames && !inside; ++i)
    {
        const Matrix44 inverse = Matrix_Inverse(Matrix44_Multiply(bone, follow->firstFrame[i]));
        inside = World_util_8221C380(TransformPoint(*position, inverse), kMargin, zone->radius, zone->height, origin,
                                     axis);
    }
    return inside;
}

// 0x8221C380. The point is brought into the cylinder's space, its axis turned to y.
bool World_util_8221C380(const Vec4& point, float margin, float radius, float height, const Vec4& origin,
                         const Vec4& axis)
{
    constexpr float kQuarterTurn = 1.5707964f; // flt_82109808
    float pitch;
    float yaw;
    Vector3_ToPitchYaw(&pitch, &yaw, axis);
    float sa;
    float ca;
    float sb;
    float cb;
    float sc;
    float cc;
    Math_SinCos(pitch + kQuarterTurn, &sa, &ca);
    Math_SinCos(yaw, &sb, &cb);
    Math_SinCos(0.0f, &sc, &cc);
    const Matrix44 frame{{{(sb * sa) * sc + cc * cb, sc * ca, (sc * cb) * sa - cc * sb, 0.0f},
                          {(sb * sa) * cc - sc * cb, cc * ca, sc * sb + (cc * cb) * sa, 0.0f},
                          {sb * ca, -sa, cb * ca, 0.0f},
                          {origin.x, origin.y, origin.z, 1.0f}}};
    const Vec4 local = TransformPoint(point, Matrix_Inverse(frame));
    if (local.y + margin < 0.0f)
        return false;
    if (local.y - margin > height)
        return false;
    const float reach = margin + radius;
    return local.z * local.z + local.x * local.x <= reach * reach;
}

// 0x821BAFF8. A running droplet stretches its last segment or, more often the longer the step, starts a new one.
void World_StepState_helper_821BAFF8(ScreenDroplets* droplets, float dt)
{
    constexpr float kTurnRate = 1.3f;
    constexpr float kSwayRange = 0.024f;
    constexpr float kFallRange = 0.2f;
    constexpr float kFallMin = 0.1f;
    const float turnChance = dt * kTurnRate;
    ScreenDropletTrail* previous = nullptr;
    ScreenDropletTrail* trail = droplets->trails;
    while (trail)
    {
        trail->age += dt;
        const float age = trail->age;
        if (age > trail->growDelay + trail->showAge)
        {
            if (age > trail->lifetime + kFadeTime)
            {
                for (ScreenDropletSegment* segment = trail->segments; segment;)
                {
                    ScreenDropletSegment* const next = segment->next;
                    Mem_Free(segment);
                    segment = next;
                }
                ScreenDropletTrail* const next = trail->next;
                trail->segments = nullptr;
                if (previous)
                    previous->next = next;
                else
                    droplets->trails = next;
                Mem_Free(trail);
                trail = next;
                --droplets->trailCount;
                continue;
            }
            ScreenDropletSegment* last = trail->segments;
            while (last->next)
                last = last->next;
            if (RandomUnit() > turnChance)
            {
                last->endX = last->speedX * dt + last->endX;
                last->endY = last->speedY * dt + last->endY;
            }
            else
            {
                auto* const next = static_cast<ScreenDropletSegment*>(Mem_AllocZeroed(sizeof(ScreenDropletSegment)));
                last->next = next;
                next->startX = last->endX;
                next->startY = last->endY;
                next->speedX = RandomUnit() * kSwayRange + last->speedX - kSwayRange * 0.5f;
                next->speedY = -(RandomUnit() * kFallRange - -kFallMin) * trail->size + std::fabs(next->speedX);
                if (next->speedY > 0.0f)
                    next->speedY = 0.0f;
                next->endX = next->speedX * dt + next->startX;
                next->endY = next->speedY * dt + next->startY;
            }
        }
        previous = trail;
        trail = trail->next;
    }

    for (ScreenDropletSplatList& list : droplets->splatLists)
    {
        ScreenDropletSplat* before = nullptr;
        ScreenDropletSplat* splat = list.splats;
        while (splat)
        {
            splat->age = dt + splat->age;
            if (splat->age < splat->lifetime + kFadeTime)
            {
                before = splat;
                splat = splat->next;
                continue;
            }
            ScreenDropletSplat* const next = splat->next;
            if (before)
                before->next = next;
            else
                list.splats = next;
            Mem_Free(splat);
            splat = next;
            --list.splatCount;
        }
    }

    if (!droplets->trails && !AnySplats(droplets))
        return;
    int32_t cameras = 0;
    for (Camera* const camera : g_viewportCameras)
    {
        if (camera)
            ++cameras;
    }
    if (cameras <= 2 && cameras > 0)
    {
        for (int32_t i = 0; i < cameras; ++i)
            g_viewportCallbacks[1][i] = RenderCallbackSlot{World_StepState_callback, droplets};
    }
}

// 0x82313498
ScreenDroplets* ScreenDroplets_Create()
{
    constexpr uint32_t kFloat3 = 0x2A23B9;
    constexpr uint32_t kFloat4 = 0x1A23A6;
    constexpr uint32_t kColour = 0x182886;
    constexpr uint8_t kPosition = 0;
    constexpr uint8_t kTexCoord = 5;
    constexpr uint8_t kColourUsage = 10;
    constexpr D3DVertexElement kEnd = {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0};
    static constexpr D3DVertexElement kTrailElements[] = {
        {0, 0, kFloat3, 0, kPosition, 0, 0}, {0, 12, kColour, 0, kColourUsage, 0, 0}, kEnd};
    static constexpr D3DVertexElement kEndElements[] = {
        {0, 0, kFloat4, 0, kPosition, 0, 0}, {0, 16, kColour, 0, kColourUsage, 0, 0}, kEnd};
    static constexpr D3DVertexElement kSplatElements[] = {{0, 0, kFloat4, 0, kPosition, 0, 0},
                                                         {0, 16, kFloat3, 0, kTexCoord, 0, 0},
                                                         {0, 28, kColour, 0, kColourUsage, 0, 0},
                                                         kEnd};

    auto* const droplets = static_cast<ScreenDroplets*>(Mem_AllocZeroed(sizeof(ScreenDroplets)));
    droplets->trailCount = 0;
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    const float unit = std::bit_cast<float>((g_randomSeed & 0x7FFFFF) | 0x3F800000) - 1.0f;
    droplets->sidewaysSpeed = unit * 0.03f - 0.015f;
    D3DVertexDeclaration* const trailDeclaration = D3DDevice_CreateVertexDeclaration(kTrailElements);
    D3DVertexDeclaration* const endDeclaration = D3DDevice_CreateVertexDeclaration(kEndElements);
    D3DVertexDeclaration* const splatDeclaration = D3DDevice_CreateVertexDeclaration(kSplatElements);

    const auto loadShaders = [](const char* vertexName, const char* pixelName, D3DVertexShader** vertex,
                                D3DPixelShader** pixel) {
        AssetId vertexId;
        AssetId pixelId;
        NamedAssets_Find(vertexName, &vertexId);
        NamedAssets_Find(pixelName, &pixelId);
        void* asset = Asset_Get(&vertexId, 0);
        *vertex = D3DDevice_CreateVertexShader(asset);
        Asset_Release(asset);
        asset = Asset_Get(&pixelId, 0);
        *pixel = D3DDevice_CreatePixelShader(asset);
        Asset_Release(asset);
    };
    loadShaders("screenDropletVertexShader", "screenDropletPixelShader", &droplets->trailVertexShader, &droplets->trailPixelShader);
    loadShaders("screenDropletEndVertexShader", "screenDropletEndPixelShader", &droplets->endVertexShader, &droplets->endPixelShader);
    loadShaders("screenDropletSplatVertexShader", "screenDropletSplatPixelShader", &droplets->splatVertexShader, &droplets->splatPixelShader);
    const uint32_t trailStride[1] = {16};
    const uint32_t endStride[1] = {20};
    const uint32_t splatStride[1] = {32};
    D3DVertexShader_Bind(droplets->trailVertexShader, trailDeclaration, trailStride);
    D3DVertexShader_Bind(droplets->endVertexShader, endDeclaration, endStride);
    D3DVertexShader_Bind(droplets->splatVertexShader, splatDeclaration, splatStride);
    D3DResource_Release(splatDeclaration);
    D3DResource_Release(endDeclaration);
    D3DResource_Release(trailDeclaration);

    const char* const textures[5] = {"screenDropletTrailAlphaMap", "screenDropletEndAlphaMap",
                                     "screenDropletSplat1Texture", "screenDropletSplat2Texture",
                                     "screenDropletSplat3Texture"};
    AssetId ids[5];
    for (int i = 0; i < 5; ++i)
        NamedAssets_Find(textures[i], &ids[i]);
    droplets->trailTexture = static_cast<TextureAsset*>(Asset_Get(&ids[0], 0));
    droplets->endTexture = static_cast<TextureAsset*>(Asset_Get(&ids[1], 0));
    for (int i = 0; i < 3; ++i)
        droplets->splatTextures[i] = static_cast<TextureAsset*>(Asset_Get(&ids[2 + i], 0));

    constexpr float kAspectRatios[3] = {0.63f, 0.96f, 1.0f};
    for (int i = 0; i < 3; ++i)
    {
        droplets->splatLists[i].aspectRatio = kAspectRatios[i];
        droplets->splatLists[i].splatCount = 0;
        droplets->splatLists[i].splats = nullptr;
    }
    return droplets;
}

// 0x823138C0
void Level_Destroy_helper_823138C0(ScreenDroplets* droplets)
{
    if (droplets->splatPixelShader)
        Resource_UnbindPixelShaderAndRelease(&droplets->splatPixelShader);
    if (droplets->splatVertexShader)
        Resource_UnbindVertexShaderAndRelease(&droplets->splatVertexShader);
    if (droplets->endPixelShader)
        Resource_UnbindPixelShaderAndRelease(&droplets->endPixelShader);
    if (droplets->endVertexShader)
        Resource_UnbindVertexShaderAndRelease(&droplets->endVertexShader);
    if (droplets->trailPixelShader)
        Resource_UnbindPixelShaderAndRelease(&droplets->trailPixelShader);
    if (droplets->trailVertexShader)
        Resource_UnbindVertexShaderAndRelease(&droplets->trailVertexShader);
    for (TextureAsset** asset : {&droplets->trailTexture, &droplets->endTexture, &droplets->splatTextures[0], &droplets->splatTextures[1],
                                 &droplets->splatTextures[2]})
    {
        if (*asset)
        {
            Asset_Release(*asset);
            *asset = nullptr;
        }
    }
    for (ScreenDropletTrail* trail = droplets->trails; trail;)
    {
        ScreenDropletTrail* const next = trail->next;
        for (ScreenDropletSegment* segment = trail->segments; segment;)
        {
            ScreenDropletSegment* const following = segment->next;
            Mem_Free(segment);
            segment = following;
        }
        trail->segments = nullptr;
        Mem_Free(trail);
        trail = next;
    }
    droplets->trailCount = 0;
    droplets->trails = nullptr;
    for (ScreenDropletSplatList& list : droplets->splatLists)
    {
        for (ScreenDropletSplat* splat = list.splats; splat;)
        {
            ScreenDropletSplat* const next = splat->next;
            Mem_Free(splat);
            splat = next;
        }
        list.splatCount = 0;
        list.splats = nullptr;
    }
    Mem_Free(droplets);
}

// 0x823146C8. Frees every splat, then every trail and its segments.
void World_OnLeaving_helper_823146C8(ScreenDroplets* droplets)
{
    for (ScreenDropletSplatList& list : droplets->splatLists)
    {
        for (ScreenDropletSplat* splat = list.splats; splat;)
        {
            ScreenDropletSplat* const next = splat->next;
            Mem_Free(splat);
            splat = next;
        }
        list.splatCount = 0;
        list.splats = nullptr;
    }
    for (ScreenDropletTrail* trail = droplets->trails; trail;)
    {
        ScreenDropletTrail* const next = trail->next;
        for (ScreenDropletSegment* segment = trail->segments; segment;)
        {
            ScreenDropletSegment* const after = segment->next;
            Mem_Free(segment);
            segment = after;
        }
        trail->segments = nullptr;
        Mem_Free(trail);
        trail = next;
    }
    droplets->trailCount = 0;
    droplets->trails = nullptr;
}

// 0x82313F50. Trails are strips of quads, then a quad at each one's end, then each splat list with its texture.
void World_StepState_callback(void* arg, int32_t viewport, float, float, float, float)
{
    auto* const droplets = static_cast<ScreenDroplets*>(arg);
    if (!droplets->trailCount && !AnySplats(droplets))
        return;
    D3DDevice* const device = g_device;
    SetDeclaration(device, nullptr);
    D3DDevice_SetVertexShader(device, droplets->trailVertexShader);
    D3DDevice_SetPixelShader(device, droplets->trailPixelShader);
    D3DDevice_SetTexture(device, 0, Game_util_821FFF38(0), SamplerBit(0));
    SetFetchBits10And13(device, 0, 2, 2);
    const uint32_t savedBit31 = device->blendEnable >> 31;
    const uint32_t saved2E6C = device->depthEnabled;
    const uint32_t savedLow2948 = device->rasterMode & 7;
    Clear2E6C(device);
    SetLow2948(device, 0);
    D3DDevice_SetStateBit31(device, 1);

    // The trails: each segment a quad as wide as the trail, the first without alpha at its start.
    constexpr float kTrailWidth = 0.01f;
    uint32_t trailVertices = 0;
    for (const ScreenDropletTrail* trail = droplets->trails; trail; trail = trail->next)
    {
        const ScreenDropletSegment* segment = trail->segments;
        if (!(trail->age > trail->showAge) || trail->viewport != viewport || trailVertices >= kMaxTrailVertices)
            continue;
        const uint32_t alpha = Alpha(Fade(trail->age, trail->lifetime)) << 24;
        const ScreenDropletSegment* previous = nullptr;
        for (; segment; segment = segment->next)
        {
            ScreenDropletTrailVertex* const v = &droplets->trailVertices[trailVertices];
            const float width = trail->size * kTrailWidth;
            v[0] = {segment->startX - width, segment->startY, -1.0f, 0};
            v[1] = {width + segment->startX, segment->startY, 1.0f, 0};
            v[2] = {width + segment->endX, segment->endY, 1.0f, 0};
            v[3] = {segment->endX - width, segment->endY, -1.0f, 0};
            const uint32_t faded = alpha | trail->color;
            v[0].color = previous ? faded : trail->color;
            v[1].color = previous ? faded : trail->color;
            v[2].color = faded;
            v[3].color = faded;
            trailVertices += 4;
            if (trailVertices >= kMaxTrailVertices)
                break;
            previous = segment;
        }
    }
    SetTextureAsset(device, 1, droplets->trailTexture);
    if (trailVertices)
        D3DDevice_DrawVerticesUP(device, kQuadList, trailVertices & ~3u, droplets->trailVertices,
                                 sizeof(ScreenDropletTrailVertex));

    // The droplets: a quad around the end of each trail's last segment, twice as opaque.
    constexpr float kEndHalfWidth = 0.012f;
    constexpr float kEndRise = 0.024f;
    constexpr float kEndHeight = 0.048f;
    D3DDevice_SetVertexShader(device, droplets->endVertexShader);
    D3DDevice_SetPixelShader(device, droplets->endPixelShader);
    uint32_t endVertices = 0;
    for (const ScreenDropletTrail* trail = droplets->trails; trail; trail = trail->next)
    {
        const ScreenDropletSegment* last = trail->segments;
        if (endVertices >= kMaxEndVertices)
            break;
        if (!(trail->age > trail->showAge) || trail->viewport != viewport)
            continue;
        const uint32_t alpha = Alpha(Fade(trail->age, trail->lifetime) * 2.0f);
        while (last->next)
            last = last->next;
        const uint32_t color = alpha << 24 | trail->color;
        const float size = trail->size;
        ScreenDropletEndVertex* const v = &droplets->endVertices[endVertices];
        endVertices += 4;
        v[0] = {last->endX - size * kEndHalfWidth, size * kEndRise + last->endY, -1.0f, -1.0f, color};
        v[1] = {size * kEndHalfWidth + last->endX, size * kEndRise + last->endY, 1.0f, -1.0f, color};
        v[2] = {v[1].x, v[1].y - size * kEndHeight, 1.0f, 1.0f, color};
        v[3] = {v[0].x, v[0].y - size * kEndHeight, -1.0f, 1.0f, color};
    }
    SetTextureAsset(device, 1, droplets->endTexture);
    if (endVertices)
        D3DDevice_DrawVerticesUP(device, kQuadList, endVertices & ~3u, droplets->endVertices,
                                 sizeof(ScreenDropletEndVertex));

    // The splats, a list at a time.
    D3DDevice_SetVertexShader(device, droplets->splatVertexShader);
    D3DDevice_SetPixelShader(device, droplets->splatPixelShader);
    for (int32_t i = 0; i < 3; ++i)
    {
        const ScreenDropletSplat* splat = droplets->splatLists[i].splats;
        if (!splat)
            continue;
        SetTextureAsset(device, 1, droplets->splatTextures[i]);
        SplatVertex vertices[kMaxSplatVertices];
        uint32_t count = 0;
        for (; splat; splat = splat->next)
        {
            if (!(splat->age > splat->showAge) || splat->viewport != viewport)
                continue;
            const uint32_t color = splat->color | Alpha(Fade(splat->age, splat->lifetime)) << 24;
            static constexpr float kCorners[4][2] = {{-1.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, -1.0f}, {-1.0f, -1.0f}};
            for (int32_t k = 0; k < 4; ++k)
            {
                vertices[count + k] = {splat->centerX, splat->centerY, kCorners[k][0], kCorners[k][1],
                                       {splat->angle, splat->width, splat->height}, color};
            }
            count += 4;
            if (count >= kMaxSplatVertices)
                break;
        }
        if (count)
            D3DDevice_DrawVerticesUP(device, kQuadList, count & ~3u, vertices, sizeof(SplatVertex));
    }

    D3DDevice_SetStateBit31(device, savedBit31);
    SetLow2948(device, savedLow2948);
    device->depthEnabled = saved2E6C;
    device->depthStencil = (device->depthStencil & ~2u) | (((device->depthStencilSurface ? saved2E6C : 0) << 1) & 2u);
    device->dirtyStates |= 0x20800;
}

// 0x82260460
void World_StepState_helper_82260460()
{
    constexpr float kPhaseRange = 0.25132743f; // flt_82109E3C
    constexpr float kPhaseMin = 0.06283186f;   // flt_82109E40
    constexpr float kDrift = 0.4f;             // flt_82100528
    constexpr float kHalfDrift = 0.2f;         // flt_82100488
    constexpr float kTurnChance = 0.03f;       // flt_82100510
    constexpr float kFlipChance = 0.1f;        // flt_820FF3BC
    MembraneWind& wind = g_membraneWind;
    wind.strength = Math_Sin_8221C130(wind.gustPhase) * wind.gustSize + wind.baseStrength;
    const float phase = RandomUnit();
    const float size = RandomUnit();
    const float strength = RandomUnit();
    wind.gustPhase = phase * kPhaseRange + wind.gustPhase + kPhaseMin;
    wind.baseStrength = strength * kDrift + wind.baseStrength - kHalfDrift;
    wind.gustSize = size * kDrift + wind.gustSize - kHalfDrift;
    if (!(wind.gustSize >= 0.25f))
        wind.gustSize = 0.25f;
    if (!(wind.gustSize <= 0.75f))
        wind.gustSize = 0.75f;
    if (!(wind.baseStrength >= wind.gustSize))
        wind.baseStrength = wind.gustSize;
    if (!(wind.baseStrength <= 1.0f))
        wind.baseStrength = 1.0f;

    bool changed = false;
    Vec4 direction = wind.driftDirection;
    if (!(RandomUnit() > kTurnChance))
    {
        const float swing = g_membraneWindJitter;
        const float across = RandomUnit();
        const float along = RandomUnit();
        const float span = swing - -swing;
        const Vec4 offset{span * along + -swing, 0.0f, span * across + -swing, 0.0f};
        direction = Normalize(Vec4{direction.x + offset.x, direction.y + offset.y, direction.z + offset.z,
                                   direction.w + offset.w});
        wind.driftDirection = direction;
        changed = true;
    }
    if (!(RandomUnit() > kFlipChance))
    {
        wind.swingsOtherWay = wind.swingsOtherWay ? 0 : 1;
        changed = true;
    }
    if (!changed)
        return;
    const Vec4 up{0.0f, 1.0f, 0.0f, 0.0f};
    const Vec4 side = Normalize(wind.swingsOtherWay ? Cross3(direction, up) : Cross3(up, direction));
    wind.direction = Normalize(Vec4{side.x * kDrift + direction.x, side.y * kDrift + direction.y,
                                side.z * kDrift + direction.z, side.w * kDrift + direction.w});
}

// 0x822F9DA0
void World_StepState_helper_822F9DA0(InstancedBodySet* set)
{
    for (InstancedBody* link = set->bodies; link; link = link->next)
    {
        void* const body = link->entity;
        Matrix44 transform;
        Common_util_82967110(HavokEntity_Motion(body), Common_util_8295F158(HavokEntity_World(body)), &transform);
        Vec4 rotation;
        hkQuaternion_setFromRotation(&rotation, &transform);
        InstancedBodyVertex* const vertices = set->vertices + link->index * 4;
        vertices[0].position = transform.r[3];
        const float turn[4] = {rotation.x, rotation.y, rotation.z, rotation.w};
        VertexFloatsToHalves(vertices[0].rotation, turn);
        for (int32_t k = 1; k < 4; ++k)
        {
            vertices[k].position = transform.r[3];
            std::memcpy(vertices[k].rotation, vertices[0].rotation, sizeof(vertices[0].rotation));
        }
    }
}

// 0x821C9910. Only the events already posted as it starts are aged.
void World_StepState_helper_821C9910(ScriptEventList* list, GameWorld* world)
{
    ScriptEventLink* link = list->next;
    const float dt = world->clock.stopTime <= 0.0f ? world->clock.timeScale * g_frameTime : 0.0f;
    if (Transitions_IsIdle())
    {
        uint32_t i = 0;
        while (InlineArray_Begin<QueuedWorldMessage>(world->queuedMessages) + i <
               InlineArray_End<QueuedWorldMessage>(world->queuedMessages))
        {
            QueuedWorldMessage* const entry = InlineArray_Begin<QueuedWorldMessage>(world->queuedMessages) + i;
            if (--entry->stepsLeft <= 0)
            {
                World_util_82394020(list, entry, nullptr, 0.0f, 0.0f);
                InlineArray_Remove(&world->queuedMessages, entry);
                continue;
            }
            ++i;
        }
    }
    while (link)
    {
        ScriptEventLink* const next = link->next;
        auto* const node = reinterpret_cast<ScriptEventNode*>(link);
        if (node->lifeTime != 0.0f)
        {
            node->lifeTime -= dt;
            if (node->lifeTime < 0.0f)
            {
                if (link->prev)
                    link->prev->next = next;
                if (next)
                    next->prev = link->prev;
                link->prev = nullptr;
                link->next = nullptr;
                Mem_Free(node);
            }
        }
        link = next;
    }
}
