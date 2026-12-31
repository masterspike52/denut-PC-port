#include "game/world_part_fe8.h"

#include <cmath>
#include <cstring>

#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/math.h"
#include "core/memory.h"
#include "game/asset_handlers.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/global_shaders.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/post_process.h"
#include "game/replay_recorder.h"
#include "game/vertex_word.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

AssetId g_rippleDecalVertexShaderId; // 0x82DF1C90
AssetId g_rippleDecalPixelShaderId;  // 0x82DF1C94
AssetId g_scorchDecalVertexShaderId; // 0x82DF1C98
AssetId g_scorchDecalPixelShaderId;  // 0x82DF1C9C
AssetId g_scorchMarkTextureId;       // 0x82DF1CA0
D3DTexture g_unusedSceneCopyView;    // 0x82DF1CA4

namespace
{
constexpr int32_t kMaxDecals = 100;

// word_82D9A214: a float3 position.
constexpr D3DVertexElement kPositionElements[] = {
    {0, 0, 0x2A23B9, 0, 0, 0, 0},
    {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0}, // D3DDECL_END
};

// The entry with the type in the world's list, or null.
VolumetricDecalSet* FindEntry(const GameWorld* world, uint32_t type)
{
    for (VolumetricDecalSet* entry = world->decalEntries; entry; entry = entry->next)
    {
        if (entry->type == type)
            return entry;
    }
    return nullptr;
}

// The texture asset's D3D texture, or null with no id.
TextureAsset* LoadTexture(const AssetId* id, D3DTexture** texture)
{
    *texture = nullptr;
    if (!id)
        return nullptr;
    auto* const asset = static_cast<TextureAsset*>(Asset_Get(id, 0));
    TextureResource_D3DTexture(asset, texture);
    return asset;
}

// The game's inlined random number: an LCG step, its low 23 bits as a float in [0, 1).
float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    const uint32_t bits = (g_randomSeed & 0x7FFFFF) | 0x3F800000;
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value - 1.0f;
}

constexpr uint32_t kLockFlags = 0x3000000;

void* LockBuffer(D3DVertexBuffer* buffer)
{
    const uint32_t base = Caff_Address(buffer->data);
    return D3DResource_Lock(buffer, 10, 0, base, 0, base, buffer->size, 0, kLockFlags);
}

void UnlockBuffer(D3DVertexBuffer* buffer)
{
    D3DResource_Unlock(buffer, Caff_Address(buffer->data), 0);
}

constexpr uint32_t kQuadList = 13;

// unk_82D9A250: a cube from -1 to 1, one quad a face.
constexpr float kCube[24][3] = {
    {-1, 1, 1},  {1, 1, 1},   {1, -1, 1},   {-1, -1, 1},  {1, 1, -1},  {-1, 1, -1}, {-1, -1, -1}, {1, -1, -1},
    {1, 1, 1},   {1, 1, -1},  {1, -1, -1},  {1, -1, 1},   {-1, 1, -1}, {-1, 1, 1},  {-1, -1, 1},  {-1, -1, -1},
    {-1, 1, -1}, {1, 1, -1},  {1, 1, 1},    {-1, 1, 1},   {-1, -1, 1}, {1, -1, 1},  {1, -1, -1},  {-1, -1, -1},
};

uint64_t SamplerBit(uint32_t sampler)
{
    return (1ull << 63) >> (sampler + 32);
}

// Sets the 3-bit fields at bits 10 and 13 of the sampler's fetch word 0, dirtying the sampler after each.
void SetSamplerAddressModes(D3DDevice* device, uint32_t sampler, uint32_t first, uint32_t second)
{
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~0x1C00u) | ((first & 7) << 10);
    device->dirtyFetchConstants |= SamplerBit(sampler);
    fetch = (fetch & ~0xE000u) | ((second & 7) << 13);
    device->dirtyFetchConstants |= SamplerBit(sampler);
}

// colourWriteMask, with colourWriteMasks's low 4 bits following it while renderTarget is set.
void SetColourWriteEnable(D3DDevice* device, uint32_t value)
{
    device->colourWriteMask = value;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | ((device->renderTarget ? value : 0u) & 0xF);
    device->dirtyStates |= 1ull << 37;
}

// One decal's cube: vertex constants 196 to 198 its rows scaled, pixel constants 197 to 199 the inverse rows and 200
// its time, age and fade. A decal with growsWithAge set grows in x and z with its age.
void DrawDecal(D3DDevice* device, const VolumetricDecal& decal, float time)
{
    constexpr float kMinGrowth = 1e-5f;  // flt_82109B08
    constexpr float kHuge = 999999.0f;   // 0x82109B48
    constexpr float kMinFadeIn = 1e-4f;  // flt_82100058
    const float elapsed = time - decal.startTime;
    float growth = 0.0f;
    float scale[4] = {decal.size[0], decal.size[1], decal.size[2], 1.0f};
    if (decal.growsWithAge)
    {
        growth = elapsed / decal.lifetime + decal.startGrowth;
        scale[0] = decal.size[0] * growth;
        scale[2] = decal.size[2] * growth;
    }
    float rows[3][4];
    for (int i = 0; i < 3; ++i)
    {
        for (int j = 0; j < 4; ++j)
            rows[i][j] = decal.worldRows[i * 4 + j] * scale[j];
    }
    D3DDevice_SetVertexShaderConstantF(device, 196, rows[0], 3, 1ull << 14);
    for (int i = 0; i < 3; ++i)
    {
        const float inverse = (decal.growsWithAge && growth <= kMinGrowth) ? kHuge : 1.0f / scale[i];
        for (int j = 0; j < 4; ++j)
            rows[i][j] = decal.inverseRows[i * 4 + j] * inverse;
    }
    D3DDevice_SetPixelShaderConstantF(device, 197, rows[0], 3, 1ull << 14);

    float fade = 1.0f;
    if (!(decal.fadeInShare < kMinFadeIn))
    {
        fade = elapsed / decal.lifetime / decal.fadeInShare;
        if (!(fade <= 1.0f))
            fade = 1.0f;
    }
    device->pixelConstant200[0] = time;
    device->pixelConstant200[1] = elapsed * 0.75f;
    device->pixelConstant200[2] = decal.strength * fade;
    device->pixelConstant200[3] = 1.0f - elapsed / decal.lifetime;
    device->dirtyPixelConstants |= 1ull << 13;
    D3DDevice_DrawVerticesUP(device, kQuadList, 24, kCube, sizeof(kCube[0]));
}
} // namespace

// 0x82331788. Makes a shader entry from the assets and puts it first in the world's list, recording event 79 when
// every asset is given.
VolumetricDecalSet* VolumetricDecals_CreateSet(GameWorld* world, const AssetId* vertexShader,
                                                  const AssetId* pixelShader, const AssetId* texture,
                                                  const AssetId* texture2, uint32_t type)
{
    constexpr int32_t kEvent = 79;
    auto* const entry = static_cast<VolumetricDecalSet*>(Mem_Alloc(sizeof(VolumetricDecalSet)));
    if (!entry)
        return nullptr;
    entry->decals = nullptr;
    void* asset = Asset_Get(vertexShader, 0);
    entry->vertexShader = D3DDevice_CreateVertexShader(asset);
    Asset_Release(asset);
    asset = Asset_Get(pixelShader, 0);
    entry->pixelShader = D3DDevice_CreatePixelShader(asset);
    Asset_Release(asset);
    const uint32_t strides[1] = {12};
    D3DVertexDeclaration* const declaration = D3DDevice_CreateVertexDeclaration(kPositionElements);
    D3DVertexShader_Bind(entry->vertexShader, declaration, strides);
    D3DResource_Release(declaration);
    entry->textureAsset = LoadTexture(texture, &entry->texture);
    entry->secondTextureAsset = LoadTexture(texture2, &entry->secondTexture);
    entry->next = world->decalEntries;
    world->decalEntries = entry;
    entry->type = type;
    entry->decalCount = 0;

    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay || !vertexShader || !pixelShader || !texture || !texture2)
        return entry;
    const uint32_t event[5] = {type, *vertexShader, *pixelShader, *texture, *texture2};
    script->recorder->RecordEvent(script, kEvent, event);
    return entry;
}

// 0x823316E8. The world's entry of type 1 or 2, made from its assets when there's none yet; null for other types.
VolumetricDecalSet* VolumetricDecals_GetOrCreateSet(GameWorld* world, uint32_t type)
{
    if (type != 1 && type != 2)
        return nullptr;
    if (VolumetricDecalSet* const entry = FindEntry(world, type))
        return entry;
    if (type == 1)
        return VolumetricDecals_CreateSet(world, &g_rippleDecalVertexShaderId, &g_rippleDecalPixelShaderId, nullptr, nullptr, 1);
    return VolumetricDecals_CreateSet(world, &g_scorchDecalVertexShaderId, &g_scorchDecalPixelShaderId, &g_scorchMarkTextureId, nullptr, 2);
}

// 0x821CE068. Adds a decal placed by the matrix to the entry, while it has fewer than 100, and records it.
void VolumetricDecalSet_AddDecal(VolumetricDecalSet* entry, const float* matrix, float width, float height,
                                   float depth, float strength, float time, float lifetime, float fadeInShare, float startGrowth,
                                   uint8_t growsWithAge)
{
    if (entry->decalCount >= kMaxDecals)
        return;
    auto* const decal = static_cast<VolumetricDecal*>(Mem_Alloc(sizeof(VolumetricDecal)));
    if (!decal)
        return;
    const float* const m = matrix;
    ++entry->decalCount;
    decal->startTime = time;
    decal->lifetime = lifetime;
    decal->strength = strength;
    decal->growsWithAge = growsWithAge;
    decal->fadeInShare = fadeInShare;
    decal->size[0] = width;
    decal->size[1] = height;
    decal->size[2] = depth;
    decal->startGrowth = startGrowth;
    for (int row = 0; row < 3; ++row)
    {
        for (int column = 0; column < 4; ++column)
            decal->worldRows[row * 4 + column] = m[column * 4 + row];
    }
    decal->inverseRows[0] = m[0];
    decal->inverseRows[1] = m[1];
    decal->inverseRows[2] = m[2];
    decal->inverseRows[3] = -(m[1] * m[13] + (m[12] * m[0] + m[2] * m[14]));
    decal->inverseRows[4] = m[4];
    decal->inverseRows[5] = m[5];
    decal->inverseRows[6] = m[6];
    decal->inverseRows[7] = -(m[4] * m[12] + (m[6] * m[14] + m[5] * m[13]));
    decal->inverseRows[8] = m[8];
    decal->inverseRows[9] = m[9];
    decal->inverseRows[10] = m[10];
    decal->inverseRows[11] = -(m[12] * m[8] + (m[14] * m[10] + m[13] * m[9]));
    decal->next = entry->decals;
    entry->decals = decal;
    VolumetricDecals_RecordDecal(entry->type, matrix, width, height, depth, strength, time, lifetime, fadeInShare, startGrowth, growsWithAge);
}

// 0x821CDF70. Records a decal with event 80 while the script records them, its time made relative to the
// recording's start.
void VolumetricDecals_RecordDecal(uint32_t type, const float* matrix, float width, float height, float depth,
                                 float strength, float time, float lifetime, float fadeInShare, float startGrowth, uint8_t growsWithAge)
{
    constexpr int32_t kEvent = 80;
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay || !script->recordsEffectsAndDecals[1])
        return;
    const GameWorld* const world = script->world;
    // The Xbox leaves the padding unset.
    struct
    {
        float matrix[16];
        uint32_t type; // 0x40
        float width;   // 0x70
        float height;  // 0x74
        float depth;   // 0x78
        float strength; // 0x68, 0x50
        float time;
        float lifetime;       // 0x64
        float fadeInShare;    // 0x6C
        float startGrowth;    // 0x80, 0x60
        uint8_t growsWithAge; // 0x7C
        uint8_t pad[0xB];
    } event{};
    static_assert(sizeof(event) == 112);
    for (int i = 0; i < 16; ++i)
        event.matrix[i] = matrix[i];
    event.type = type;
    event.width = width;
    event.height = height;
    event.depth = depth;
    event.strength = strength;
    event.time = (world->clock.replayTime - script->replaySave->recording->startTime) + (time - world->clock.time);
    event.lifetime = lifetime;
    event.fadeInShare = fadeInShare;
    event.startGrowth = startGrowth;
    event.growsWithAge = growsWithAge;
    script->recorder->RecordEvent(script, kEvent, &event);
}

// 0x821FD6E0. Draws every entry's decals that have started as cubes over the scene copy, and frees those that ended.
void VolumetricDecals_Draw(GameWorld* world, int32_t viewport)
{
    constexpr uint64_t kSampler0 = 1ull << 31;
    constexpr uint64_t kSampler1 = 1ull << 30;
    constexpr uint64_t kSampler2 = 1ull << 29;
    constexpr uint64_t kSampler3 = 1ull << 28;
    const float time = world->clock.time;
    if (!world->decalEntries)
        return;
    D3DDevice* const device = g_device;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const uint32_t savedColourWriteMask = device->colourWriteMask;
    const uint32_t savedStencilPass = (device->depthStencil >> 14) & 7;
    device->depthEnabled = 0;
    device->depthStencil &= ~2u;
    device->dirtyStates |= 0x20800;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    SetColourWriteEnable(device, 7);
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    device->depthStencil &= ~0x1C000u;
    device->dirtyStates |= 0x800;

    // Vertex constants 192 to 195: the view and projection, transposed. Pixel constants 192 to 196: the depth terms,
    // the inverse focal lengths and the view's inverse as rows.
    const ViewportView& slot = g_viewportViews[viewport];
    const Matrix44 v = slot.isActive ? slot.view : g_viewMatrix;
    const Matrix44 p = slot.isActive ? slot.projection : g_projectionMatrix;
    const Matrix44 viewProjection = Matrix44_Transpose(Matrix44_Multiply(v, p));
    D3DDevice_SetVertexShaderConstantF(device, 192, &viewProjection.r[0].x, 4, 1ull << 15);
    const float constants[5][4] = {
        {p.r[2].z, -p.r[3].z, -p.r[2].w, p.r[3].w},
        {1.0f / p.r[0].x, 1.0f / p.r[1].y, 0.0f, 0.0f},
        {v.r[0].x, v.r[0].y, v.r[0].z, -(v.r[3].x * v.r[0].x + (v.r[3].z * v.r[0].z + v.r[3].y * v.r[0].y))},
        {v.r[1].x, v.r[1].y, v.r[1].z, -(v.r[1].x * v.r[3].x + (v.r[1].z * v.r[3].z + v.r[1].y * v.r[3].y))},
        {v.r[2].x, v.r[2].y, v.r[2].z, -(v.r[2].x * v.r[3].x + (v.r[2].z * v.r[3].z + v.r[2].y * v.r[3].y))},
    };
    D3DDevice_SetPixelShaderConstantF(device, 192, constants[0], 5, 3ull << 14);

    device->rasterMode = (device->rasterMode & ~7u) | 1;
    device->dirtyStates |= 0x40;
    for (uint32_t sampler = 0; sampler < 4; ++sampler)
        SetSamplerAddressModes(device, sampler, 2, 2);
    D3DDevice_SetTexture(device, 0, PostProcess_GetViewportDepth(), kSampler0);
    D3DDevice_SetTexture(device, 3, PostProcess_GetViewportDepthAsColour(), kSampler3);
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;

    for (VolumetricDecalSet* entry = world->decalEntries; entry; entry = entry->next)
    {
        D3DDevice_SetVertexShader(device, entry->vertexShader);
        D3DDevice_SetPixelShader(device, entry->pixelShader);
        D3DDevice_SetTexture(device, 1, entry->texture, kSampler1);
        D3DDevice_SetTexture(device, 2, entry->secondTexture, kSampler2);
        VolumetricDecal* previous = nullptr;
        VolumetricDecal* decal = entry->decals;
        while (decal)
        {
            if (!(time < decal->startTime) && !(decal->lifetime + decal->startTime <= time))
            {
                DrawDecal(device, *decal, time);
            }
            else if (time >= decal->startTime)
            {
                VolumetricDecal* const next = decal->next;
                if (previous)
                    previous->next = next;
                else
                    entry->decals = next;
                Mem_Free(decal);
                decal = next;
                --entry->decalCount;
                continue;
            }
            previous = decal;
            decal = decal->next;
        }
    }

    device->rasterMode = (device->rasterMode & ~7u) | savedCullMode;
    device->dirtyStates |= 0x40;
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    SetColourWriteEnable(device, savedColourWriteMask);
    device->depthStencil = (device->depthStencil & ~0x1C000u) | (savedStencilPass << 14);
    device->dirtyStates |= 0x800;
}

// 0x82331C88. Each sprite gets a place in a 200-wide box, a random axis and angle, a spin of up to 2pi either way and
// a square size; the set holds both assets.
void WorldWind_AddSpriteSet(GameWorld* world, const AssetId* id, const AssetId* id2,
                                         uint32_t count, float minSize, float maxSize)
{
    constexpr float kTwoPi = 6.2831855f;   // flt_8210987C
    constexpr float kFourPi = 12.566371f;  // flt_8210A1B4
    auto* const set = static_cast<WorldWindSpriteSet*>(Mem_Alloc(sizeof(WorldWindSpriteSet)));
    set->textureAsset = id ? static_cast<TextureAsset*>(Asset_Get(id, 0)) : nullptr;
    set->secondTextureAsset = id2 ? static_cast<TextureAsset*>(Asset_Get(id2, 0)) : nullptr;
    set->placementBuffer = D3DDevice_CreateVertexBuffer((count * 40 + 15) & ~15u, 0, 0);
    set->cornerBuffer = D3DDevice_CreateVertexBuffer(count * 32, 0, 0);
    set->lockedPlacements = LockBuffer(set->placementBuffer);
    auto* sprite = static_cast<uint8_t*>(set->lockedPlacements);
    auto* corners = static_cast<uint8_t*>(LockBuffer(set->cornerBuffer));
    // The turn: a rotation, four zeros, its axis, then the spin.
    float turn[12] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f};
    for (uint32_t i = 0; i < count; ++i, sprite += 40, corners += 32)
    {
        float position[3];
        position[0] = RandomUnit() * 200.0f - 100.0f;
        position[1] = RandomUnit() * 200.0f - 100.0f;
        position[2] = RandomUnit() * 200.0f - 50.0f;
        std::memcpy(sprite, position, sizeof(position));
        const float z = RandomUnit() * 2.0f - 1.0f;
        const float y = RandomUnit() * 2.0f - 1.0f;
        const float x = RandomUnit() * 2.0f - 1.0f;
        const float halfAngle = RandomUnit() * kTwoPi * 0.5f;
        float axis[3] = {x, y, z};
        const float lengthSq = x * x + y * y + z * z;
        if (lengthSq != 0.0f)
        {
            const float scale = 1.0f / std::sqrt(lengthSq);
            axis[0] *= scale;
            axis[1] *= scale;
            axis[2] *= scale;
        }
        const float s = static_cast<float>(std::sin(static_cast<double>(halfAngle)));
        const float c = static_cast<float>(std::cos(static_cast<double>(halfAngle)));
        turn[0] = axis[0] * s;
        turn[1] = axis[1] * s;
        turn[2] = axis[2] * s;
        turn[3] = c;
        turn[8] = axis[0];
        turn[9] = axis[1];
        turn[10] = axis[2];
        turn[11] = RandomUnit() * kFourPi - kTwoPi;
        uint32_t turnHalves[6];
        VertexFloatsToHalves(turnHalves, turn);
        std::memcpy(sprite + 0x10, turnHalves, sizeof(turnHalves));

        const float size = RandomUnit() * (maxSize - minSize) + minSize;
        float corner[4] = {-size, size, 0.0f, 0.0f};
        uint32_t cornerHalves[4][2];
        VertexFloatsToHalves(cornerHalves[0], corner);
        corner[0] = size;
        corner[2] = 1.0f;
        VertexFloatsToHalves(cornerHalves[1], corner);
        corner[1] = -size;
        corner[3] = 1.0f;
        VertexFloatsToHalves(cornerHalves[2], corner);
        corner[0] = -size;
        corner[2] = 0.0f;
        VertexFloatsToHalves(cornerHalves[3], corner);
        std::memcpy(corners, cornerHalves, sizeof(cornerHalves));
    }
    UnlockBuffer(set->cornerBuffer);
    UnlockBuffer(set->placementBuffer);
    set->spriteCount = count;
    set->next = world->wind.spriteSets;
    world->wind.spriteSets = set;
}

// 0x82331598, given world+0xFE8 on the Xbox.
void VolumetricDecals_Init(GameWorld* world)
{
    constexpr uint32_t kViewFormat = 0x18280186;
    NamedAssets_Find("fxVolumetricDecalRenderVertexShader", &g_rippleDecalVertexShaderId);
    NamedAssets_Find("fxVolumetricDecalRenderRipplePixelShader", &g_rippleDecalPixelShaderId);
    NamedAssets_Find("fxVolumetricDecalRenderVertexShader", &g_scorchDecalVertexShaderId);
    NamedAssets_Find("fxVolumetricDecalRenderBackgroundPixelShader", &g_scorchDecalPixelShaderId);
    NamedAssets_Find("fxScorchMarkTexture", &g_scorchMarkTextureId);
    AssetId cull;
    NamedAssets_Find("fxVolumetricDecalCullVertexShader", &cull);
    void* const asset = Asset_Get(&cull, 0);
    world->decalCullShader = D3DDevice_CreateVertexShader(asset);
    Asset_Release(asset);
    const uint32_t strides[1] = {12};
    D3DVertexDeclaration* const declaration = D3DDevice_CreateVertexDeclaration(kPositionElements);
    D3DVertexShader_Bind(world->decalCullShader, declaration, strides);
    D3DResource_Release(declaration);
    world->decalEntries = nullptr;

    D3DTexture* const source = PostProcess_GetViewportDepth();
    D3DSurfaceDesc desc;
    D3DTexture_GetLevelDesc(source, 0, &desc);
    const uint32_t base = source->baseAddressWord & ~0xFFFu;
    XGSetTextureHeader(desc.width, desc.height, 1, 0, kViewFormat, 0, 0, 0, desc.width * 4, &g_unusedSceneCopyView, nullptr,
                       nullptr);
    XGOffsetBaseTextureAddress(&g_unusedSceneCopyView, base, 0);
}

// 0x8232E488. The two targets sit at EDRAM tile 1864, and secondTexture's memory follows colorTexture's.
void WorldAmbientOcclusion_Init(WorldAmbientOcclusion* ssao)
{
    // unk_82D9A3E4: a float2 position.
    static constexpr D3DVertexElement kElements[] = {
        {0, 0, 0x2C23A5, 0, 0, 0, 0},
        {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0},
    };
    const char* const pixelNames[5] = {"fxSSAOPixelShader", "fxSSAOZConstructPixelShader", "fxSSAODialatePixelShader",
                                       "fxSSAOBlurPixelShader", "fxSSAOBlendPixelShader"};
    AssetId vertexId;
    AssetId pixelIds[5];
    NamedAssets_Find("fxSSAOVertexShader", &vertexId);
    for (int i = 0; i < 5; ++i)
        NamedAssets_Find(pixelNames[i], &pixelIds[i]);
    void* asset = Asset_Get(&vertexId, 0);
    ssao->vertexShader = D3DDevice_CreateVertexShader(asset);
    Asset_Release(asset);
    for (int i = 0; i < 5; ++i)
    {
        asset = Asset_Get(&pixelIds[i], 0);
        ssao->pixelShaders[i] = D3DDevice_CreatePixelShader(asset);
        Asset_Release(asset);
    }
    if (!ssao->vertexShader || !ssao->pixelShaders[0] || !ssao->pixelShaders[2] || !ssao->pixelShaders[3] || !ssao->pixelShaders[4])
        return;

    const uint32_t strides[1] = {8};
    D3DVertexDeclaration* const declaration = D3DDevice_CreateVertexDeclaration(kElements);
    D3DVertexShader_Bind(ssao->vertexShader, declaration, strides);
    D3DResource_Release(declaration);
    const D3DSurfaceParameters parameters{1864, 0, 0};
    ssao->colorSurface = D3DDevice_CreateSurface(640, 360, 0x18280186, 0, &parameters);
    ssao->secondSurface = D3DDevice_CreateSurface(640, 360, 0x2DA2ABA4, 0, &parameters);
    D3DTexture header;
    uint32_t size = 0;
    std::memcpy(ssao->colorTexture, PostProcess_LargeBufferTexture(&header, 640, 360, 0x28000102, 0, &size),
                sizeof(ssao->colorTexture));
    std::memcpy(ssao->secondTexture, PostProcess_LargeBufferTexture(&header, 640, 360, 0x2DA2AB5E, size, nullptr),
                sizeof(ssao->secondTexture));
}

// 0x82331950
void VolumetricDecalSet_Destroy(VolumetricDecalSet* entry)
{
    if (entry->vertexShader)
        Resource_UnbindVertexShaderAndRelease(&entry->vertexShader);
    if (entry->pixelShader)
        Resource_UnbindPixelShaderAndRelease(&entry->pixelShader);
    if (entry->textureAsset)
    {
        Asset_Release(entry->textureAsset);
        entry->textureAsset = nullptr;
        entry->texture = nullptr;
    }
    if (entry->secondTextureAsset)
    {
        Asset_Release(entry->secondTextureAsset);
        entry->secondTextureAsset = nullptr;
        entry->secondTexture = nullptr;
    }
    for (VolumetricDecal* decal = entry->decals; decal;)
    {
        VolumetricDecal* const next = decal->next;
        decal->next = nullptr;
        Mem_Free(decal);
        decal = next;
    }
    entry->next = nullptr;
    Mem_Free(entry);
}

// 0x82332388
void WorldWind_ReleaseResources(WorldWind* wind)
{
    if (wind->memExportVertexShader)
        Resource_UnbindVertexShaderAndRelease(&wind->memExportVertexShader);
    if (wind->memExportPixelShader)
        Resource_UnbindPixelShaderAndRelease(&wind->memExportPixelShader);
    if (wind->renderVertexShader)
        Resource_UnbindVertexShaderAndRelease(&wind->renderVertexShader);
    if (wind->renderPixelShader)
        Resource_UnbindPixelShaderAndRelease(&wind->renderPixelShader);
    if (wind->noiseTexture)
    {
        Asset_Release(wind->noiseTexture);
        wind->noiseTexture = nullptr;
    }
    if (wind->windTexture)
        Resource_UnbindAndRelease(&wind->windTexture);
    for (WorldWindSpriteSet* set = wind->spriteSets; set;)
    {
        WorldWindSpriteSet* const next = set->next;
        if (set->textureAsset)
        {
            Asset_Release(set->textureAsset);
            set->textureAsset = nullptr;
        }
        if (set->secondTextureAsset)
        {
            Asset_Release(set->secondTextureAsset);
            set->secondTextureAsset = nullptr;
        }
        if (set->placementBuffer)
        {
            set->lockedPlacements = LockBuffer(set->placementBuffer);
            UnlockBuffer(set->placementBuffer);
            D3DResource_Release(set->placementBuffer);
            set->placementBuffer = nullptr;
            set->lockedPlacements = nullptr;
        }
        if (set->cornerBuffer)
        {
            D3DResource_Release(set->cornerBuffer);
            set->cornerBuffer = nullptr;
        }
        set->next = nullptr;
        Mem_Free(set);
        set = next;
    }
    wind->spriteSets = nullptr;
}
