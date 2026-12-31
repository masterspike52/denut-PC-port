#include "game/render_frame.h"

#include <cmath>
#include <cstring>

#include "core/frame_timer.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/vector_constants.h"
#include "game/app.h"
#include "game/asset_handlers.h"
#include "game/audio.h"
#include "game/billboards.h"
#include "game/camera.h"
#include "game/depth_of_field.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/fx_blobs.h"
#include "game/fx_fog.h"
#include "game/fx_systems.h"
#include "game/game_hooks.h"
#include "game/global_shaders.h"
#include "game/gpu_particles.h"
#include "game/hud_draw.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/misc_textures.h"
#include "game/movie.h"
#include "game/named_assets.h"
#include "game/photo_mode.h"
#include "game/post_process.h"
#include "game/random_points.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/world_effects.h"
#include "game/world_part_fe8.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "libraries/xmedia.h"

namespace
{
constexpr uint64_t kSampler0 = 1ull << 31;
constexpr uint64_t kSampler1 = 1ull << 30;

// depthEnabled, with depthStencil bit 1 following it while depthStencilSurface is set.
void SetDepthTest(D3DDevice* device, uint32_t value)
{
    device->depthEnabled = value;
    device->depthStencil = (device->depthStencil & ~2u) | (((device->depthStencilSurface ? value : 0) & 1) << 1);
    device->dirtyStates |= 0x20800;
}

// colourWriteMask, with colourWriteMasks's low 4 bits following it while renderTarget is set.
void SetColourWriteEnable(D3DDevice* device, uint32_t value)
{
    device->colourWriteMask = value;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | ((device->renderTarget ? value : 0u) & 0xF);
    device->dirtyStates |= 1ull << 37;
}

// A FLOAT2 position, the vertex declaration of the full-screen effects.
constexpr D3DVertexElement kPositionElements[] = {
    {0, 0, 0x2C23A5, 0, 0, 0, 0},
    {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0},
};

// The full-screen triangle the effects draw as a rectangle list.
constexpr float kScreenCorners[3][2] = {{-1.0f, 1.0f}, {1.0f, 1.0f}, {-1.0f, -1.0f}};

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

const Matrix44& ViewMatrix(int32_t viewport)
{
    const ViewportView& slot = g_viewportViews[viewport];
    return slot.isActive ? slot.view : g_viewMatrix;
}

const Matrix44& ProjectionMatrix(int32_t viewport)
{
    const ViewportView& slot = g_viewportViews[viewport];
    return slot.isActive ? slot.projection : g_projectionMatrix;
}

// A device viewport edge as the Xbox reads it back: truncated to 64 bits, then its low 32 bits unsigned.
float ViewportEdge(float value)
{
    return static_cast<float>(static_cast<uint32_t>(static_cast<int64_t>(value)));
}

int32_t CameraCount()
{
    int32_t count = 0;
    for (Camera* camera : g_viewportCameras)
    {
        if (camera)
            ++count;
    }
    return count;
}
} // namespace

// 0x822412B8. The world's draw pass for the viewport; pass 1 runs with the depth range flipped, and pass 4 draws the
// photo mode and front end over the full screen. Past pass 4 it does nothing.
void World_DrawPass(GameWorld* world, int32_t pass, int32_t viewport)
{
    D3DDevice* device = g_device;
    const float time = world->clock.time;
    switch (pass)
    {
    case 0:
    {
        RenderFrameMessage message = {};
        message.drawContext = g_drawContexts[0];
        message.drawMode = 4;
        message.boneSlot = world->frameIndex;
        message.viewport = static_cast<uint32_t>(viewport);
        message.color = Vec4{kVecOne.x, kVecOne.y, kVecOne.z, kVecOne.w};
        World_DrawDepthQuad(world);
        World_DrawScene(world, viewport);
        device = g_device;
        device->alphaTest &= ~8u;
        device->dirtyStates |= 0x40200;
        device = g_device;
        device->alphaTest &= ~0x10u;
        device->dirtyStates |= 0x200;
        World_DrawSceneObjects(&world->sceneObjects, &message);
        if (world->effectManager)
            EffectManager_DrawFirstPass(world->effectManager, world, time, viewport);
        World_DrawParticleBuffers(world, viewport);
        World_DrawInstancedBodies(world, viewport);
        WorldWind_StepAndDraw(world, viewport);
        WorldRenderer_DrawSecondObjectGroup(world->renderer, viewport);
        D3DViewport current;
        D3DDevice_GetViewport(g_device, &current);
        WorldObjectHolder_DrawLastBucket(world->objectHolder, &message, world->bufferIndex, &current);
        break;
    }
    case 1:
    {
        D3DViewport inverted;
        D3DDevice_GetViewport(g_device, &inverted);
        inverted.minZ = 1.0f;
        inverted.maxZ = 0.0f;
        D3DDevice_SetViewport(g_device, &inverted);
        WorldRenderer_DrawThirdObjectGroup(world->renderer, viewport);
        device = g_device;
        device->fetchConstants[0][5] |= 0x18;
        device->dirtyFetchConstants |= kSampler0;
        device = g_device;
        device->fetchConstants[1][5] |= 0x18;
        device->dirtyFetchConstants |= kSampler1;
        World_DrawGhostBlocks(world, viewport);
        World_DrawMotionBlur(world, viewport);
        if (CameraCount() == 1)
            VolumeClouds_AdvanceCommandBuffer(world);
        World_DrawBlobSets(world, viewport);
        if (world->effectManager)
            EffectManager_DrawSecondPass(world->effectManager, time, viewport);
        if (g_hudRenderHook)
            g_hudRenderHook(world, 1, static_cast<uint32_t>(viewport));
        break;
    }
    case 2:
        if (world->effectManager)
            EffectManager_DrawThirdPass(world->effectManager, time, viewport);
        World_DrawRain(world, viewport, time);
        D3DDevice_SetShaderGPRAllocation(g_device, 0, 32, 96);
        world->chameleon.isDrawn[0] = 0;
        world->chameleon.isDrawn[1] = 0;
        World_DrawChameleonEffect(world, viewport);
        break;
    case 3:
        World_DrawBloomObjectGroup(world, viewport);
        Billboards_DrawQueued(viewport);
        QueuedQuads_Draw(world->screenQuads);
        Viewport_DrawLayers(viewport);
        break;
    case 4:
    {
        World_DrawMovie(world);
        const D3DViewport full{0, 0, g_displaySettings.width, g_displaySettings.height, 0.0f, 1.0f};
        D3DDevice_SetViewport(g_device, &full);
        PhotoMode_DrawPhoto(World_GetPhotoMode(world));
        Render_ResetDeviceState();
        SetDepthTest(g_device, 0);
        device = g_device;
        device->alphaReference = 0.0f;
        device->dirtyStates |= 0x8000000;
        const bool intro = world->movie.movie && world->movie.isShowingIntro && world->movie.raisesButtonBar;
        if (!g_klungoPongScenes)
            Frontend_Draw(0, intro);
        SetDepthTest(g_device, 1);
        Watermark_DrawQueued();
        break;
    }
    default:
        break;
    }
}

// 0x821D4008. Hands each object on the list the message through RenderFrame; the next is read first.
void World_DrawSceneObjects(WorldLink* list, const RenderFrameMessage* message)
{
    WorldLink* link = list->next;
    while (link)
    {
        SceneListObject* const object = SceneListObject::FromLink(link);
        link = link->next;
        object->RenderFrame(message);
    }
}

// 0x822595A0. Draws the world's 0xBB8 particle buffers tiled, with the resolved scene on sampler 1.
void World_DrawParticleBuffers(GameWorld* world, int32_t viewport)
{
    const float time = world->clock.time;
    WorldParticleBuffer* entry = world->particleBuffers;
    D3DDevice_SetTexture(g_device, 1, PostProcess_GetViewportDepth(), kSampler1);
    for (; entry; entry = entry->next)
    {
        entry->buffer->drawnThisFrame = 0;
        GpuParticleBuffer_Draw(entry->buffer, time, static_cast<uint32_t>(viewport), true);
    }
}

// 0x8238AF50. Draws bucket 34's objects shown in the viewport and stepped for the index; the first drawn also gets
// BeginDraw. The Xbox also hands BeginDraw the viewport, which none reads.
void WorldObjectHolder_DrawLastBucket(WorldObjectHolder* holder, const RenderFrameMessage* message, int32_t index,
                                      const D3DViewport*)
{
    bool begun = false;
    for (WorldLink* link = holder->objects->buckets[34].next; link; link = link->next)
    {
        WorldObject* const object = WorldObject::FromLink(link);
        const int32_t shown = message->viewport ? object->isShownSecond : object->isShown;
        if (!shown || !object->isStepped[index])
            continue;
        if (!begun)
        {
            object->BeginDraw(message);
            begun = true;
        }
        object->Draw(message, index);
    }
}

// kWorldObjectBucketRanges: the world object buckets of each draw group, as {first, end, next group}.
const WorldObjectBucketRange kWorldObjectBucketRanges[5] = {{0, 9, 1}, {9, 23, 2}, {23, 26, 3}, {26, 31, 4}, {31, 35, 0}};

// 0x8238AE50. Draws the group's buckets as 8238AF50 draws bucket 34: each bucket's first object drawn also gets
// BeginDraw, handed the viewport on the Xbox.
void WorldObjectHolder_DrawGroup(WorldObjectHolder* holder, int32_t group, const RenderFrameMessage* message, int32_t index,
                   const D3DViewport*)
{
    const int32_t viewportIndex = static_cast<int32_t>(message->viewport);
    for (int32_t bucket = kWorldObjectBucketRanges[group].firstBucket; bucket < kWorldObjectBucketRanges[group].endBucket; ++bucket)
    {
        bool begun = false;
        for (WorldLink* link = holder->objects->buckets[bucket].next; link; link = link->next)
        {
            WorldObject* const object = WorldObject::FromLink(link);
            const int32_t shown = viewportIndex ? object->isShownSecond : object->isShown;
            if (!shown || !object->isStepped[index])
                continue;
            if (!begun)
            {
                object->BeginDraw(message);
                begun = true;
            }
            object->Draw(message, index);
        }
    }
}

// 0x8226D1E0. Moves the clouds on to the next of their first three command buffers, starting at the first.
void VolumeClouds_AdvanceCommandBuffer(GameWorld* world)
{
    VolumeClouds& clouds = world->volumeClouds;
    if (!clouds.isReady)
        return;
    VolumeCloudsCommandBuffer* const current = clouds.currentCommands;
    if (!current)
        clouds.currentCommands = clouds.commandBuffers[0];
    else if (current == clouds.commandBuffers[0])
        clouds.currentCommands = clouds.commandBuffers[1];
    else if (current == clouds.commandBuffers[1])
        clouds.currentCommands = clouds.commandBuffers[2];
    else
        clouds.currentCommands = clouds.commandBuffers[0];
}

// 0x821BAF40. Once any blob set has blobs in the viewport, draws each whose last blob hasn't ended.
void World_DrawBlobSets(GameWorld* world, int32_t viewport)
{
    FxBlobSetEntry* const first = world->blobsManager.sets;
    const float time = world->clock.time;
    FxBlobSetEntry* set = first;
    while (set && !(set->blobSet && set->blobSet->drawnInViewport[viewport]))
        set = set->next;
    if (!set)
        return;
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 64, 64);
    for (set = first; set; set = set->next)
    {
        if (!(time > set->blobSet->lastEndTime))
            FxBlobs_Render(set->blobSet, time, viewport);
    }
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 32, 96);
}

// 0x821DC530. Draws the world's instanced bodies with the viewport's view and projection in vertex constants 192 to
// 195, then puts back the states it changed.
void World_DrawInstancedBodies(GameWorld* world, int32_t viewport)
{
    const Matrix44 view = ViewMatrix(viewport);
    const Matrix44 projection = ProjectionMatrix(viewport);
    Matrix44 both;
    Matrix4_MultiplyUnaligned(&both.r[0].x, &view.r[0].x, &projection.r[0].x);
    const Matrix44 transposed = Matrix44_Transpose(both);
    D3DDevice_SetVertexShaderConstantF(g_device, 192, &transposed.r[0].x, 4, 0x8000);
    D3DDevice* device = g_device;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const uint32_t savedBit31 = device->blendEnable >> 31;
    const uint32_t savedAlphaTest = (device->alphaTest >> 3) & 1;
    const uint32_t savedColourWriteMask = device->colourWriteMask;
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    device = g_device;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    SetColourWriteEnable(g_device, 7);
    device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, world->instancedBodyVertexShader);
    D3DDevice_SetPixelShader(g_device, world->instancedBodyPixelShader);
    for (InstancedBodySet* set = world->instancedBodies; set; set = set->next)
        InstancedBodySet_Draw(set);
    SetColourWriteEnable(g_device, savedColourWriteMask);
    device = g_device;
    device->rasterMode = (device->rasterMode & ~7u) | savedCullMode;
    device->dirtyStates |= 0x40;
    D3DDevice_SetAlphaBlendEnable(g_device, savedBit31);
    device = g_device;
    device->alphaTest = (device->alphaTest & ~8u) | (savedAlphaTest << 3);
    device->dirtyStates |= 0x40200;
}

// 0x822F9FD0. Draws the set's bodies as quads from its vertex buffer with its two textures.
void InstancedBodySet_Draw(InstancedBodySet* set)
{
    constexpr uint32_t kQuadList = 13;
    D3DDevice_SetStreamSource(g_device, 0, set->vertexBuffer, 0, sizeof(InstancedBodyVertex), 1);
    D3DDevice_SetTexture(g_device, 0, set->texture, kSampler0);
    D3DDevice_SetTexture(g_device, 1, set->secondTexture, kSampler1);
    D3DDevice_DrawVertices(g_device, kQuadList, 0, static_cast<uint32_t>(set->bodyCount) * 4);
}

// 0x82332180. Loads the wind's shaders and noise; with the export vertex shader and both render shaders made, binds
// their declarations and sets the gust defaults.
void WorldWind_Init(GameWorld* world, WorldWind* wind)
{
    // word_82D9A178: a sprite's position and its three half4 turn words, 40 bytes.
    constexpr D3DVertexElement kExportElements[] = {
        {0, 0, 0x1A23A6, 0, 0, 0, 0},
        {0, 0x10, 0x1A2360, 0, 5, 0, 0},
        {0, 0x18, 0x1A2360, 0, 5, 1, 0},
        {0, 0x20, 0x1A2360, 0, 5, 2, 0},
        {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0},
    };
    // word_82D9A1B4: the position and first turn word, then stream 1's two half2 corner words.
    constexpr D3DVertexElement kRenderElements[] = {
        {0, 0, 0x1A23A6, 0, 0, 0, 0},
        {0, 0x10, 0x1A2360, 0, 5, 0, 0},
        {1, 0, 0x2C235F, 0, 5, 1, 0},
        {1, 4, 0x2C235F, 0, 5, 2, 0},
        {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0},
    };
    AssetId exportVertexId;
    AssetId exportPixelId;
    AssetId renderVertexId;
    AssetId renderPixelId;
    AssetId noiseId;
    NamedAssets_Find("fxWindMemExportVertexShader", &exportVertexId);
    NamedAssets_Find("fxWindMemExportDummyPixelShader", &exportPixelId);
    NamedAssets_Find("fxWindRenderVertexShader", &renderVertexId);
    NamedAssets_Find("fxWindRenderPixelShader", &renderPixelId);
    NamedAssets_Find("noise1D", &noiseId);
    void* microcode = Asset_Get(&exportVertexId, 0);
    wind->memExportVertexShader = D3DDevice_CreateVertexShader(microcode);
    Asset_Release(microcode);
    microcode = Asset_Get(&exportPixelId, 0);
    wind->memExportPixelShader = D3DDevice_CreatePixelShader(microcode);
    Asset_Release(microcode);
    microcode = Asset_Get(&renderVertexId, 0);
    wind->renderVertexShader = D3DDevice_CreateVertexShader(microcode);
    Asset_Release(microcode);
    microcode = Asset_Get(&renderPixelId, 0);
    wind->renderPixelShader = D3DDevice_CreatePixelShader(microcode);
    Asset_Release(microcode);
    wind->noiseTexture = static_cast<TextureAsset*>(Asset_Get(&noiseId, 0));
    if (!wind->memExportVertexShader || !wind->renderVertexShader || !wind->renderPixelShader)
        return;

    const uint32_t strides[2] = {40, 8};
    D3DVertexDeclaration* declaration = D3DDevice_CreateVertexDeclaration(kExportElements);
    D3DVertexShader_Bind(wind->memExportVertexShader, declaration, strides);
    D3DResource_Release(declaration);
    declaration = D3DDevice_CreateVertexDeclaration(kRenderElements);
    D3DVertexShader_Bind(wind->renderVertexShader, declaration, strides);
    D3DResource_Release(declaration);
    wind->strength = 1.0f;
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    const uint32_t bits = (g_randomSeed & 0x7FFFFF) | 0x3F800000;
    float unit;
    std::memcpy(&unit, &bits, sizeof(unit));
    wind->gustHigh = 15.0f;
    wind->gustLow = 10.0f;
    wind->gustChance = 0.005f;
    wind->strengthRate = (unit - 1.0f) * 5.0f + 10.0f;
    wind->windTexture = nullptr;
    wind->lastTime = world->clock.time;
    wind->spriteSets = nullptr;
}

// 0x821BC280. While the world has wind sprites and time has moved on, steps the wind's strength and exports each set's
// sprites forward on the GPU, then draws them unless the environment hides them in the viewport.
void WorldWind_StepAndDraw(GameWorld* world, int32_t viewport)
{
    constexpr uint32_t kPointList = 1;
    constexpr uint32_t kQuadList = 13;
    constexpr float kAlphaRef = 0.68627453f; // flt_8210A2BC, 175 / 255
    WorldWind& wind = world->wind;
    if (!wind.renderVertexShader || !wind.renderPixelShader || !wind.windTexture || !wind.spriteSets)
        return;
    const float now = world->clock.time;
    const float step = now - wind.lastTime;
    wind.lastTime = now;

    D3DDevice* device = g_device;
    const uint32_t savedAlphaTest = (device->alphaTest >> 3) & 1;
    const uint32_t savedColourWriteMask = device->colourWriteMask;
    const uint32_t savedAlphaRef = static_cast<uint32_t>(static_cast<int64_t>(device->alphaReference * 255.0f + 0.5f));
    device->alphaReference = kAlphaRef;
    device->dirtyStates |= 0x8000000;
    device = g_device;
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    SetColourWriteEnable(g_device, 7);
    device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;

    if (step != 0.0f)
    {
        D3DDevice_SetPredication(g_device, 3);
        D3DDevice_SetVertexShader(g_device, wind.memExportVertexShader);
        D3DDevice_SetPixelShader(g_device, wind.memExportPixelShader);
        D3DDevice_SetTexture(g_device, 0, wind.windTexture, kSampler0);
        SetSamplerAddressModes(g_device, 0, 2, 2);
        device = g_device;
        device->fetchConstants[0][0] = (device->fetchConstants[0][0] & ~0x70000u) | (2u << 16);
        device->dirtyFetchConstants |= kSampler0;
        D3DTexture* noise = nullptr;
        TextureResource_D3DTexture(wind.noiseTexture, &noise);
        D3DDevice_SetTexture(g_device, 1, noise, kSampler1);

        wind.strength *= Math_PowFast(0.6f, step);
        if (!(wind.strength >= 1.0f))
            wind.strength = 1.0f;
        wind.strength = wind.strengthRate * step + wind.strength;
        wind.strengthRate *= Math_PowFast(0.5f, step);
        // The chance is for a thirtieth of a second.
        if (Random_ChanceSeeded(&g_randomSeed, 1.0f - std::pow(1.0f - wind.gustChance, step * 30.0f)))
            wind.strengthRate = Random_FloatInRangeSeeded(&g_randomSeed, wind.gustLow, wind.gustHigh) + wind.strengthRate;
        const float strength = wind.strength;
        const float damping = Math_PowFast(0.95f, step);
        D3DDevice_SetVertexShaderConstantF(g_device, 195, &wind.lowCorner.x, 2, 0xC000);

        // Vertex constant 197: viewport 0's eye, raised by 10 and kept to 150 high.
        const Matrix44 view = ViewMatrix(0);
        const Vec4* const r = view.r;
        float height = 10.0f - (r[1].x * r[3].x + (r[1].z * r[3].z + r[1].y * r[3].y));
        if (height > 150.0f)
            height = 150.0f;
        device = g_device;
        device->vertexConstant197[0] = -(r[3].x * r[0].x + (r[3].z * r[0].z + r[0].y * r[3].y));
        device->vertexConstant197[1] = height;
        device->vertexConstant197[2] = -(r[2].x * r[3].x + (r[2].z * r[3].z + r[2].y * r[3].y));
        device->vertexConstant197[3] = 0.0f;
        device->dirtyVertexConstants |= 0x4000;

        // Vertex constants 192 and 193 export each sprite's 40 bytes back over its buffer. The Xbox keeps bits
        // 0xC0F8 of uninitialised stack words in the first set's format words.
        for (WorldWindSpriteSet* set = wind.spriteSets; set; set = set->next)
        {
            const uint32_t address = (D3D_GpuAddress(set->lockedPlacements) >> 2) | 0x40000000;
            const uint32_t count = 0x4B000000 | ((set->spriteCount * 5) & 0x7FFFFF);
            device = g_device;
            device->vertexConstants192To193[0][0] = address;
            device->vertexConstants192To193[0][1] = 0x4B000000;
            device->vertexConstants192To193[0][2] = 0x4B072502;
            device->vertexConstants192To193[0][3] = count;
            device->dirtyVertexConstants |= 0x8000;
            device = g_device;
            device->vertexConstants192To193[1][0] = address;
            device->vertexConstants192To193[1][1] = 0x4B000000;
            device->vertexConstants192To193[1][2] = 0x4B072001;
            device->vertexConstants192To193[1][3] = count;
            device->dirtyVertexConstants |= 0x8000;
            device = g_device;
            const float values[4] = {step, strength, damping, 1.0f / static_cast<float>(set->spriteCount)};
            std::memcpy(device->vertexConstant194, values, sizeof(values));
            device->dirtyVertexConstants |= 0x8000;
            D3DDevice_SetStreamSource(g_device, 0, set->placementBuffer, 0, 40, 1);
            D3DDevice_BeginExport(g_device, 0, set->placementBuffer, 0);
            D3DDevice_DrawVertices(g_device, kPointList, 0, set->spriteCount);
            D3DDevice_EndExport(g_device, 0, set->placementBuffer, 0);
        }
        D3DDevice_SetPredication(g_device, 0);
    }

    if (!world->environment->isUnderwater[viewport])
    {
        D3DDevice_SetVertexShader(g_device, wind.renderVertexShader);
        D3DDevice_SetPixelShader(g_device, wind.renderPixelShader);
        const Matrix44 transform = Matrix44_Transpose(Matrix44_Multiply(ViewMatrix(viewport), ProjectionMatrix(viewport)));
        D3DDevice_SetVertexShaderConstantF(g_device, 192, &transform.r[0].x, 4, 0x8000);
        device = g_device;
        const Vec4 light = g_environmentConstants.lightDirection;
        device->pixelConstant192[0] = light.x;
        device->pixelConstant192[1] = light.y;
        device->pixelConstant192[2] = light.z;
        device->pixelConstant192[3] = light.w;
        device->dirtyPixelConstants |= 0x8000;
        for (WorldWindSpriteSet* set = wind.spriteSets; set; set = set->next)
        {
            D3DDevice_SetStreamSource(g_device, 0, set->placementBuffer, 0, 40, 1);
            D3DDevice_SetStreamSource(g_device, 1, set->cornerBuffer, 0, 8, 1);
            if (set->textureAsset)
            {
                D3DTexture* texture = nullptr;
                TextureResource_D3DTexture(set->textureAsset, &texture);
                D3DDevice_SetTexture(g_device, 0, texture, kSampler0);
            }
            if (set->secondTextureAsset)
            {
                D3DTexture* texture = nullptr;
                TextureResource_D3DTexture(set->secondTextureAsset, &texture);
                D3DDevice_SetTexture(g_device, 1, texture, kSampler1);
            }
            D3DDevice_DrawVertices(g_device, kQuadList, 0, set->spriteCount * 4);
        }
    }

    device = g_device;
    device->alphaReference = static_cast<float>(savedAlphaRef) * 0.0039215689f; // flt_82109874, 1 / 255
    device->dirtyStates |= 0x8000000;
    device = g_device;
    device->alphaTest = (device->alphaTest & ~8u) | (savedAlphaTest << 3);
    device->dirtyStates |= 0x40200;
    SetColourWriteEnable(g_device, savedColourWriteMask);
}

// 0x821FE748. Draws the world's quad lists over the scene, unless the environment hides them in the viewport, with
// the scene's colour and depth in samplers 3 to 5; lists that stopped adding are skipped.
void World_DrawDecalBatches(GameWorld* world, int32_t viewport)
{
    constexpr uint32_t kQuadList = 13;
    const WorldQuadLists* const lists = world->quadLists;
    if (!lists || world->environment->isUnderwater[viewport])
        return;
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 16, 112);
    const Matrix44& view = ViewMatrix(viewport);
    const Matrix44 transform = Matrix44_Transpose(Matrix44_Multiply(view, ProjectionMatrix(viewport)));
    const float time = world->clock.time;
    const Vec4* const r = view.r;
    const Vec4 eye{-(r[3].z * r[0].z + (r[3].x * r[0].x + r[3].y * r[0].y)),
                   -(r[3].z * r[1].z + (r[3].x * r[1].x + r[3].y * r[1].y)),
                   -(r[3].z * r[2].z + (r[3].x * r[2].x + r[3].y * r[2].y)), time};

    // Vertex constants 192 to 197: the transform, the time and the view's third column. The Xbox leaves 196's y, z
    // and w unset.
    const Vec4 vertexConstants[6] = {transform.r[0], transform.r[1], transform.r[2], transform.r[3],
                                     Vec4{time, 0.0f, 0.0f, 0.0f}, Vec4{r[0].z, r[1].z, r[2].z, r[3].z}};
    D3DDevice_SetVertexShaderConstantF(g_device, 192, &vertexConstants[0].x, 6, 0xC000);
    const Vec4 pixelConstants[12] = {
        Vec4{0.0f, 1.0f, 0.0f, 0.0f},
        Vec4{0.6f, 0.6f, 0.6f, 1.0f},
        Vec4{5.0f, 10.0f, g_compressorThreshold, 1.0f},
        Vec4{0.5f, 0.5f, 0.5f, 1.0f},
        Vec4{-12.0f, 15.0f, 3.0f, 1.0f},
        Vec4{0.5f, 0.5f, 0.5f, 1.0f},
        Vec4{1e-4f, 1e-5f, 1e-4f, 1e-5f},
        eye,
        transform.r[0],
        transform.r[1],
        transform.r[2],
        transform.r[3],
    };
    D3DDevice_SetPixelShaderConstantF(g_device, 192, &pixelConstants[0].x, 12, 0xE000);

    D3DDevice* device = g_device;
    const uint32_t savedDepthWrite = (device->depthStencil >> 2) & 1;
    const uint32_t savedBit31 = device->blendEnable >> 31;
    const uint32_t savedBits0 = device->blendModes & 0x1F;
    const uint32_t savedBits8 = (device->blendModes >> 8) & 0x1F;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const uint32_t savedColourWriteMask = device->colourWriteMask;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    SetColourWriteEnable(g_device, 7);
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    device = g_device;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    D3DDevice_SetDepthBias(g_device, 4e-5f); // flt_8210A2EC
    for (uint32_t sampler = 3; sampler <= 5; ++sampler)
        SetSamplerAddressModes(g_device, sampler, 2, 2);
    D3DDevice_SetTexture(g_device, 3, &g_screenTexture, SamplerBit(3));
    D3DDevice_SetTexture(g_device, 4, &g_depthTexture, SamplerBit(4));
    D3DDevice_SetTexture(g_device, 5, &g_depthColourView, SamplerBit(5));
    device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;

    // Pixel constant 206: the device viewport's size and corner as shares of the screen.
    D3DViewport rect;
    D3DDevice_GetViewport(g_device, &rect);
    const auto screenWidth = static_cast<float>(static_cast<int32_t>(g_displaySettings.width));
    const auto screenHeight = static_cast<float>(static_cast<int32_t>(g_displaySettings.height));
    device = g_device;
    device->pixelConstant206[0] = static_cast<float>(rect.width) / screenWidth;
    device->pixelConstant206[1] = static_cast<float>(rect.height) / screenHeight;
    device->pixelConstant206[2] = static_cast<float>(rect.x) / screenWidth;
    device->pixelConstant206[3] = static_cast<float>(rect.y) / screenHeight;
    device->dirtyPixelConstants |= 0x1000;
    SetDepthTest(g_device, 1);

    // Pixel constants 204 and 205: one over the list's sizes and value, then the values themselves.
    for (const QuadList* list = lists->quadLists; list; list = list->next)
    {
        if (list->isSuspended)
            continue;
        D3DDevice_SetVertexShader(g_device, list->vertexShader);
        D3DDevice_SetPixelShader(g_device, list->pixelShader);
        const float sizes[8] = {1.0f / list->quadLength, 1.0f / list->quadWidth, 1.0f / list->quadDepth, 10.0f,
                                0.0f,               list->quadLength,        list->quadWidth,        0.0f};
        D3DDevice_SetPixelShaderConstantF(g_device, 204, sizes, 2, 0x1000);
        if (list->texture)
        {
            D3DDevice_SetTexture(g_device, 0, list->texture, kSampler0);
            SetSamplerAddressModes(g_device, 0, 0, 0);
        }
        if (list->secondTexture)
        {
            D3DDevice_SetTexture(g_device, 1, list->secondTexture, kSampler1);
            SetSamplerAddressModes(g_device, 1, 0, 0);
        }
        if (list->thirdTexture)
        {
            D3DDevice_SetTexture(g_device, 2, list->thirdTexture, SamplerBit(2));
            SetSamplerAddressModes(g_device, 2, 2, 0);
        }
        D3DDevice_SetStreamSource(g_device, 0, list->vertexBuffer, 0, 32, 1);
        D3DDevice_SetBlendOp(g_device, 0);
        if (list->blendMode < 2)
        {
            D3DDevice_SetSrcBlend(g_device, 6);
            D3DDevice_SetDestBlend(g_device, 7);
        }
        D3DDevice_DrawVertices(g_device, kQuadList, 0, list->slotCount * 4);
    }

    D3DDevice_SetTexture(g_device, 2, nullptr, SamplerBit(2));
    D3DDevice_SetDestBlend(g_device, savedBits8);
    D3DDevice_SetSrcBlend(g_device, savedBits0);
    D3DDevice_SetAlphaBlendEnable(g_device, savedBit31);
    SetColourWriteEnable(g_device, savedColourWriteMask);
    device = g_device;
    device->depthStencil = (device->depthStencil & ~4u) | (savedDepthWrite << 2);
    device->dirtyStates |= 0x800;
    device = g_device;
    device->rasterMode = (device->rasterMode & ~7u) | savedCullMode;
    device->dirtyStates |= 0x40;
    D3DDevice_SetDepthBias(g_device, 0.0f);
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 32, 96);
}

// 0x8232D688. Loads the rain's shaders and texture, binds the vertex shaders to their vertices and tips the fall
// direction up to 0.3 radians about a random level axis.
void WorldRain_Init(WorldRain* rain)
{
    // word_82D9A444: a FLOAT3 position and a FLOAT3 texture coordinate, 24 bytes.
    constexpr D3DVertexElement kStreakElements[] = {
        {0, 0, 0x2A23B9, 0, 0, 0, 0},
        {0, 0xC, 0x2A23B9, 0, 5, 0, 0},
        {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0},
    };
    // word_82D9A468: a FLOAT4 position and a FLOAT4 texture coordinate, 32 bytes.
    constexpr D3DVertexElement kCompositeElements[] = {
        {0, 0, 0x1A23A6, 0, 0, 0, 0},
        {0, 0x10, 0x1A23A6, 0, 5, 0, 0},
        {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0},
    };
    constexpr Vec4 kDown{0.0f, -1.0f, 0.0f, 1.0f}; // unk_82168920
    AssetId streakVertexId;
    AssetId compositeVertexId;
    AssetId streakPixelId;
    AssetId compositePixelId;
    AssetId textureId;
    NamedAssets_Find("fxRainBillboardVertexShader", &streakVertexId);
    NamedAssets_Find("fxRainBillboardPixelShader", &streakPixelId);
    NamedAssets_Find("fxRainCompositeBillboardVertexShader", &compositeVertexId);
    NamedAssets_Find("fxRainCompositeBillboardPixelShader", &compositePixelId);
    NamedAssets_Find("fxRainBillboardTexture", &textureId);
    void* microcode = Asset_Get(&streakVertexId, 0);
    rain->streakVertexShader = D3DDevice_CreateVertexShader(microcode);
    Asset_Release(microcode);
    microcode = Asset_Get(&compositeVertexId, 0);
    rain->compositeVertexShader = D3DDevice_CreateVertexShader(microcode);
    Asset_Release(microcode);
    microcode = Asset_Get(&streakPixelId, 0);
    rain->streakPixelShader = D3DDevice_CreatePixelShader(microcode);
    Asset_Release(microcode);
    microcode = Asset_Get(&compositePixelId, 0);
    rain->compositePixelShader = D3DDevice_CreatePixelShader(microcode);
    Asset_Release(microcode);
    rain->texture = static_cast<TextureAsset*>(Asset_Get(&textureId, 0));

    uint32_t stride = 24;
    D3DVertexDeclaration* declaration = D3DDevice_CreateVertexDeclaration(kStreakElements);
    D3DVertexShader_Bind(rain->streakVertexShader, declaration, &stride);
    D3DResource_Release(declaration);
    stride = 32;
    declaration = D3DDevice_CreateVertexDeclaration(kCompositeElements);
    D3DVertexShader_Bind(rain->compositeVertexShader, declaration, &stride);
    D3DResource_Release(declaration);
    rain->unk2C = 0;
    rain->amount = 0.0f;
    rain->unk24 = 0.0f;

    const float axisZ = Random_FloatInRangeSeeded(&g_randomSeed, -1.0f, 1.0f);
    const float axisX = Random_FloatInRangeSeeded(&g_randomSeed, -1.0f, 1.0f);
    const float tilt = Random_FloatInRangeSeeded(&g_randomSeed, -0.3f, 0.3f);
    const Vec4 axis = Vec3_Normalize(Vec4{axisX, 0.0f, axisZ, 0.0f});
    float sine;
    float cosine;
    Math_SinCos(tilt, &sine, &cosine);
    rain->direction = Vec3_TransformNormal(kDown, Matrix44_RotationNormal(axis, sine, cosine));
}

// 0x821BB6D0. While it rains, draws streak walls 500 before and behind the camera, turned so the streaks fall along
// the rain's direction on screen, then the composite tent over the camera. The time scrolls both down.
void World_DrawRain(GameWorld* world, int32_t viewport, float time)
{
    constexpr uint32_t kQuadList = 13;
    struct StreakVertex
    {
        float position[3];
        float texcoord[3];
    };
    struct CompositeVertex
    {
        float position[4];
        float texcoord[4];
    };
    WorldRain& rain = world->rain;
    if (rain.amount <= 0.0f)
        return;

    // The turn from straight down to the rain's direction, both seen flat on the screen, about the camera's level
    // forward.
    const Matrix44& view = ViewMatrix(viewport);
    const Matrix44& projection = ProjectionMatrix(viewport);
    Vec4 fall = Vec3_TransformNormal(rain.direction, view);
    fall.z = 0.0f;
    Vec4 down = Vec3_TransformNormal(Vec4{0.0f, -1.0f, 0.0f, 0.0f}, view); // flt_820FF2E8
    down.z = 0.0f;
    fall = Vec3_Normalize(fall);
    down = Vec3_Normalize(down);
    const float cosine = fall.x * down.x + fall.y * down.y + fall.z * down.z;
    const float angle = fall.x > 0.0f ? -Math_Acos(cosine) : Math_Acos(cosine);
    const float sine = Math_PolynomialSin(angle);
    float flatLength = std::sqrt(view.r[2].z * view.r[2].z + view.r[0].z * view.r[0].z);
    if (!(flatLength >= 1e-5f)) // flt_82109B08
        flatLength = 1e-5f;
    const float inverse = 1.0f / flatLength;
    const Vec4 forward{view.r[0].z * inverse, 0.0f, view.r[2].z * inverse, 0.0f};
    const Matrix44 transform = Matrix44_Transpose(
        Matrix44_Multiply(Matrix44_RotationNormal(forward, sine, cosine), Matrix44_Multiply(view, projection)));
    D3DDevice_SetVertexShaderConstantF(g_device, 192, &transform.r[0].x, 4, 0x8000);

    // The camera's place and its right 600 out, on the ground.
    const float eyeX = -(view.r[3].x * view.r[0].x + (view.r[0].y * view.r[3].y + view.r[0].z * view.r[3].z));
    const float eyeZ = -(view.r[3].z * view.r[2].z + (view.r[2].y * view.r[3].y + view.r[3].x * view.r[2].x));
    const float rightX = view.r[0].x * 600.0f;
    const float rightZ = view.r[2].x * 600.0f;
    const float scroll = time * -0.3f;
    const float streakScroll = scroll * 2.0f;
    const float streakBottom = streakScroll + 1.945f;
    const float farX = forward.x * -500.0f;
    const float farZ = forward.z * -500.0f;
    const float nearX = forward.x * -10.0f;
    const float nearZ = forward.z * -10.0f;
    const float compositeBottom = scroll + 3.89f;
    const float compositeBottom2 = scroll + 38.9f;
    constexpr float kCompositeWidth = 400.0f; // flt_82DA32D0
    const float backLeftX = eyeX - rightX + farX;
    const float backLeftZ = eyeZ - rightZ + farZ;
    const float backRightX = eyeX + farX + rightX;
    const float backRightZ = eyeZ + farZ + rightZ;
    const float frontLeftX = eyeX - (farX + rightX);
    const float frontLeftZ = eyeZ - (farZ + rightZ);
    const float frontRightX = rightX - farX + eyeX;
    const float frontRightZ = rightZ - farZ + eyeZ;
    const StreakVertex streaks[8] = {
        {{backLeftX, 800.0f, backLeftZ}, {0.0f, streakScroll, 0.0f}},
        {{backRightX, 800.0f, backRightZ}, {5.0f, streakScroll, 0.0f}},
        {{backRightX, -600.0f, backRightZ}, {5.0f, streakBottom, 10.0f}},
        {{backLeftX, -600.0f, backLeftZ}, {0.0f, streakBottom, 10.0f}},
        {{frontLeftX, 800.0f, frontLeftZ}, {0.0f, streakScroll, 0.0f}},
        {{frontRightX, 800.0f, frontRightZ}, {5.0f, streakScroll, 0.0f}},
        {{frontRightX, -600.0f, frontRightZ}, {5.0f, streakBottom, 10.0f}},
        {{frontLeftX, -600.0f, frontLeftZ}, {0.0f, streakBottom, 10.0f}},
    };
    const CompositeVertex composite[8] = {
        {{eyeX - rightX, 800.0f, eyeZ - rightZ, 0.0f}, {0.0f, scroll, 0.0f, scroll}},
        {{eyeX + rightX, 800.0f, eyeZ + rightZ, 0.0f}, {60.0f, scroll, kCompositeWidth, scroll}},
        {{eyeX + nearX + rightX, -600.0f, eyeZ + nearZ + rightZ, 10.0f},
         {60.0f, compositeBottom, kCompositeWidth, compositeBottom2}},
        {{eyeX - rightX + nearX, -600.0f, eyeZ - rightZ + nearZ, 10.0f},
         {0.0f, compositeBottom, 0.0f, compositeBottom2}},
        {{eyeX - rightX, 800.0f, eyeZ - rightZ, 0.0f}, {0.0f, scroll, 0.0f, scroll}},
        {{eyeX + rightX, 800.0f, eyeZ + rightZ, 0.0f}, {60.0f, scroll, kCompositeWidth, scroll}},
        {{rightX - nearX + eyeX, -600.0f, rightZ - nearZ + eyeZ, 10.0f},
         {60.0f, compositeBottom, kCompositeWidth, compositeBottom2}},
        {{eyeX - (nearX + rightX), -600.0f, eyeZ - (nearZ + rightZ), 10.0f},
         {0.0f, compositeBottom, 0.0f, compositeBottom2}},
    };

    D3DDevice* device = g_device;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const uint32_t savedFetch10 = (device->fetchConstants[0][0] >> 10) & 7;
    const uint32_t savedFetch13 = (device->fetchConstants[0][0] >> 13) & 7;
    const uint32_t savedBit31 = device->blendEnable >> 31;
    const uint32_t savedDepthWrite = (device->depthStencil >> 2) & 1;
    const uint32_t savedColourWriteMask = device->colourWriteMask;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    SetColourWriteEnable(g_device, 7);
    device = g_device;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    SetSamplerAddressModes(g_device, 0, 0, 0);
    device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DTexture* texture;
    TextureResource_D3DTexture(rain.texture, &texture);
    D3DDevice_SetTexture(g_device, 0, texture, kSampler0);
    D3DDevice_SetVertexShader(g_device, rain.streakVertexShader);
    D3DDevice_SetPixelShader(g_device, rain.streakPixelShader);
    SetDepthTest(g_device, 1);
    D3DDevice_DrawVerticesUP(g_device, kQuadList, 8, streaks, sizeof(streaks[0]));
    D3DDevice_SetVertexShader(g_device, rain.compositeVertexShader);
    D3DDevice_SetPixelShader(g_device, rain.compositePixelShader);
    SetDepthTest(g_device, 0);
    D3DDevice_DrawVerticesUP(g_device, kQuadList, 8, composite, sizeof(composite[0]));

    SetDepthTest(g_device, 1);
    device = g_device;
    device->rasterMode = (device->rasterMode & ~7u) | savedCullMode;
    device->dirtyStates |= 0x40;
    D3DDevice_SetAlphaBlendEnable(g_device, savedBit31);
    SetColourWriteEnable(g_device, savedColourWriteMask);
    device = g_device;
    device->depthStencil = (device->depthStencil & ~4u) | (savedDepthWrite << 2);
    device->dirtyStates |= 0x800;
    SetSamplerAddressModes(g_device, 0, savedFetch10, savedFetch13);
}

namespace
{
// Another picture size needs another texture, which has no frame yet.
void FitLastFrame(FxMotionBlur* blur)
{
    constexpr uint32_t kFormat = 0x18280186;
    if (blur->lastFrame)
    {
        D3DSurfaceDesc desc;
        D3DTexture_GetLevelDesc(blur->lastFrame, 0, &desc);
        if (desc.width == g_displaySettings.width && desc.height == g_displaySettings.height)
            return;
        Resource_UnbindAndRelease(&blur->lastFrame);
    }
    for (uint8_t& hasLastFrame : blur->hasLastFrame)
        hasLastFrame = 0;
    blur->lastFrame =
        D3DDevice_CreateTexture(g_displaySettings.width, g_displaySettings.height, 1, 1, 0, kFormat, 0, 3);
}
} // namespace

// 0x82323D08. Makes the motion blur's last-frame texture and shaders and binds the vertex shader to 8-byte positions.
void FxMotionBlur_Init(FxMotionBlur* blur)
{
    for (int32_t i = 0; i < 2; ++i)
    {
        blur->hasLastFrame[i] = 0;
        blur->blurredFrames[i] = 0;
    }
    FitLastFrame(blur);
    AssetId vertexId;
    AssetId pixelId;
    NamedAssets_Find("fxMotionBlurVertexShader", &vertexId);
    NamedAssets_Find("fxMotionBlurPixelShader", &pixelId);
    void* microcode = Asset_Get(&vertexId, 0);
    blur->vertexShader = D3DDevice_CreateVertexShader(microcode);
    Asset_Release(microcode);
    microcode = Asset_Get(&pixelId, 0);
    blur->pixelShader = D3DDevice_CreatePixelShader(microcode);
    Asset_Release(microcode);
    const uint32_t strides[1] = {8};
    D3DVertexDeclaration* const declaration = D3DDevice_CreateVertexDeclaration(kPositionElements);
    D3DVertexShader_Bind(blur->vertexShader, declaration, strides);
    D3DResource_Release(declaration);
}

// 0x8226D308. While the viewport's camera has flag 8 and has moved more than 2 since the last frame, blends the frame
// with the last one by half that distance (scaled to 30 frames a second, at most 0.99) and keeps the result. The Xbox
// counts the frame that first makes the shaders in viewport 0's blurredFrames, whichever viewport it is.
void World_DrawMotionBlur(GameWorld* world, int32_t viewport)
{
    constexpr uint32_t kRectList = 8;
    FxMotionBlur& blur = world->motionBlur;
    const Camera* const camera = g_viewportCameras[viewport];
    Vec4& last = blur.lastCameraPositions[viewport];
    float distance = 0.0f;
    if (camera->flags & 8)
    {
        const float dx = camera->lookAt.x - last.x;
        const float dy = camera->lookAt.y - last.y;
        const float dz = camera->lookAt.z - last.z;
        const float squared = dx * dx + dy * dy + dz * dz;
        distance = squared == 0.0f ? squared : std::sqrt(squared);
    }
    if (!(camera->flags & 8) || !(distance > 2.0f))
    {
        blur.blurredFrames[viewport] = 0;
        blur.hasLastFrame[viewport] = 0;
        return;
    }
    if (!blur.vertexShader || !blur.pixelShader)
    {
        FxMotionBlur_Init(&blur);
        blur.blurredFrames[0] = 1;
        return;
    }
    FitLastFrame(&blur);
    const float half = distance * 0.5f;
    const float* const current = g_device->viewport;
    const auto x = static_cast<uint32_t>(static_cast<int64_t>(current[0]));
    const auto y = static_cast<uint32_t>(static_cast<int64_t>(current[1]));
    const auto width = static_cast<uint32_t>(static_cast<int64_t>(current[2]));
    const auto height = static_cast<uint32_t>(static_cast<int64_t>(current[3]));
    const D3DRect rect{static_cast<int32_t>(x), static_cast<int32_t>(y), static_cast<int32_t>(width + x),
                       static_cast<int32_t>(height + y)};
    const uint32_t point[2] = {x, y};
    if (!blur.hasLastFrame[viewport])
    {
        D3DDevice_Resolve(g_device, 0, &rect, blur.lastFrame, point, 0, 0, nullptr, 1.0f, 0, nullptr);
        last = camera->lookAt;
        blur.hasLastFrame[viewport] = 1;
        return;
    }
    D3DDevice_Resolve(g_device, 0, &rect, PostProcess_GetCurrentViewportCopy(viewport), nullptr, 0, 0, nullptr, 1.0f, 0,
                      nullptr);
    SetDepthTest(g_device, 0);
    D3DDevice* device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, blur.vertexShader);
    D3DDevice_SetPixelShader(g_device, blur.pixelShader);
    D3DDevice_SetTexture(g_device, 0, blur.lastFrame, kSampler0);
    D3DDevice_SetTexture(g_device, 1, PostProcess_GetCurrentViewportCopy(viewport), kSampler1);
    float scale = 1.0f;
    const float step = world->clock.timeScale * g_frameTime;
    if (!(world->clock.stopTime > 0.0f) && step > 0.0f)
        scale = (1.0f / 30.0f) / step; // flt_82109E44
    const Vec4 now = camera->lookAt;
    if (camera->flags & 8)
    {
        float amount = scale * half;
        if (amount > 1.0f)
            amount = 1.0f;
        const auto screenWidth = static_cast<float>(g_displaySettings.width);
        const auto screenHeight = static_cast<float>(g_displaySettings.height);
        const float constants[8] = {amount * 0.99f,
                                    0.0f,
                                    0.0f,
                                    0.0f,
                                    static_cast<float>(width) / screenWidth,
                                    static_cast<float>(height) / screenHeight,
                                    static_cast<float>(x) / screenWidth,
                                    static_cast<float>(y) / screenHeight};
        D3DDevice_SetPixelShaderConstantF(g_device, 192, constants, 2, 0x8000);
        SetColourWriteEnable(g_device, 7);
        D3DDevice_DrawVerticesUP(g_device, kRectList, 3, kScreenCorners, sizeof(kScreenCorners[0]));
        SetColourWriteEnable(g_device, 15);
    }
    last.x = now.x;
    last.y = now.y;
    last.z = now.z;
    D3DDevice_Resolve(g_device, 0, &rect, blur.lastFrame, point, 0, 0, nullptr, 1.0f, 0, nullptr);
    SetDepthTest(g_device, 1);
    ++blur.blurredFrames[viewport];
}

// 0x821BDDB0. Draws the world's playing movie. While fadeInTime or fadeOutStart gives it a fade, the frame is resolved,
// the movie drawn and the resolved frame drawn back over the screen at the fade's alpha.
void World_DrawMovie(GameWorld* world)
{
    WorldMovie& movies = world->movie;
    if (!movies.movie)
        return;
    if (movies.state != 2 && movies.state != 3 && movies.state != 4 && movies.state != 5)
        return;
    bool fading = false;
    float alpha = 1.0f;
    if (movies.fadeInTime > 0.0f)
    {
        const float in = Math_Remap(movies.time, movies.fadeInTime, 0.0f, 0.0f, 1.0f);
        alpha = 1.0f - in >= 0.0f ? in : 1.0f;
        fading = true;
    }
    if (movies.fadeOutStart > 0.0f)
    {
        const float out = Math_Remap(movies.time, movies.fadeOutStart, movies.movie->length, 0.0f, 1.0f);
        alpha = alpha - out >= 0.0f ? out : alpha;
        fading = true;
    }
    if (!fading)
    {
        movies.frameRendered = Movie_RenderFrame(movies.movie, movies.renderFlags);
        return;
    }
    D3DDevice_Resolve(g_device, 0, nullptr, &g_screenTexture, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
    Movie* const movie = movies.movie;
    if (!movie->isDrawnByXui && movie->player)
    {
        g_notDrawingMovie = 0;
        XMedia2Player_RenderNextFrame(movie->player, reinterpret_cast<void*>(static_cast<intptr_t>(movies.renderFlags)), nullptr);
        g_notDrawingMovie = 1;
    }
    D3DDevice_SetVertexShader(g_device, g_textureVertexShader);
    D3DDevice_SetPixelShader(g_device, g_pixelShaders[8]); // dword_82E18620
    D3DDevice_SetTexture(g_device, 0, &g_screenTexture, kSampler0);
    D3DDevice* device = g_device;
    device->pixelConstant0[0] = 1.0f;
    device->pixelConstant0[1] = 1.0f;
    device->pixelConstant0[2] = 1.0f;
    device->pixelConstant0[3] = alpha;
    device->dirtyPixelConstants |= 1ull << 63;
    D3DDevice_SetViewportEnabled(g_device, 1);
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    D3DDevice_SetBlendOp(g_device, 0);
    D3DDevice_SetSrcBlend(g_device, 6);
    D3DDevice_SetDestBlend(g_device, 7);
    device = g_device;
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    Render_DrawFullscreenTriangleUnitUV(g_displaySettings.width, g_displaySettings.height, g_device);
}

// 0x821BE100. The level's photo mode; a null world means the current one.
PhotoMode* World_GetPhotoMode(GameWorld* world)
{
    if (!world)
        world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    if (!world || !world->level)
        return nullptr;
    return &world->level->photoMode;
}

// 0x821BA5A8
void Watermark_DrawQueued()
{
    if (!g_watermarkText[0])
        return;
    Watermark_Draw();
    g_watermarkText[0] = 0;
}

// 0x821C9A40. Draws the quads queued this frame between the 2D begin and end.
void QueuedQuads_Draw(QueuedQuads* quads)
{
    Render_BeginScreenDraw();
    for (int32_t i = 0; i < quads->quadCount; ++i)
    {
        const ScreenQuad& entry = quads->quads[i];
        ScreenQuad_Draw(entry.texture, entry.position, entry.scale, entry.angle, entry.color, entry.frame);
    }
    Render_EndScreenDraw();
}

// 0x822DE458. A queued quad: the texture's half size times scale, turned by angle about y (the Xbox inlines
// XMQuaternionRotationRollPitchYaw and XMQuaternionNormalize), then moved to position.
void ScreenQuad_Draw(const TextureRecord* texture, const float* position, const float* scale,
                                      float angle, uint32_t color, uint8_t frame)
{
    const float height = static_cast<float>(TextureRecord_GetHeight(texture));
    const float width = static_cast<float>(TextureRecord_GetWidth(texture));
    const float angles[3] = {0.0f, angle, 0.0f};
    Matrix44 transform = Matrix44_Multiply(Matrix44_Scaling(width * scale[0] * 0.5f, scale[1] * height * 0.5f, 1.0f),
                                           Matrix44_RotationQuaternion(Quat_Normalize(Quat_FromEuler(angles))));
    transform.r[3] = Vec4{transform.r[3].x + position[0], transform.r[3].y + position[1], transform.r[3].z,
                          transform.r[3].w};
    TextureRecord_BindFrame(texture, 0, frame);
    ScreenQuad_DrawUnitQuad(color, &transform);
}

// 0x822E01D0. A unit quad through transform and the screen-space projection, in one RGBA colour turned to ARGB.
void ScreenQuad_DrawUnitQuad(uint32_t color, const Matrix44* transform)
{
    struct Vertex
    {
        float x, y;
        uint32_t color;
        float u, v;
    };
    constexpr uint32_t kQuadList = 13;

    const Matrix44 constants = Matrix44_Transpose(Matrix44_Multiply(*transform, g_projectionMatrix));
    D3DDevice_SetVertexShaderConstantF(g_device, 0, &constants.r[0].x, 4, 1ull << 63);
    D3DDevice* const device = g_device;
    if (auto* const vertices = static_cast<Vertex*>(D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(Vertex))))
    {
        const uint32_t argb = (color >> 8) | (color << 24);
        vertices[0] = Vertex{-1.0f, 1.0f, argb, 0.0f, 1.0f};
        vertices[1] = Vertex{1.0f, 1.0f, argb, 1.0f, 1.0f};
        vertices[2] = Vertex{1.0f, -1.0f, argb, 1.0f, 0.0f};
        vertices[3] = Vertex{-1.0f, -1.0f, argb, 0.0f, 0.0f};
        device->commandPosition = device->verticesEnd;
    }
}

// 0x82253470. The outermost of nested 2D begins sets up the screen-space view, alpha testing over 5/255 and the
// plain textured shaders.
void Render_BeginScreenDraw()
{
    if (++g_screenDrawDepth != 1)
        return;
    Render_SetPixelProjection();
    Render_ResetDeviceState();
    D3DDevice* device = g_device;
    device->alphaTest |= 8;
    device->dirtyStates |= 0x200;
    device->dirtyStates |= 0x40000;
    device = g_device;
    device->alphaReference = 5.0f / 255.0f; // flt_8210A24C
    device->dirtyStates |= 0x8000000;
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    Render_SetDepthMode(2, g_device);
    Render_SetScreenShaders();
}

// 0x821BA520. Ends a 2D begin; the outermost then handles a pending reset.
void Render_EndScreenDraw()
{
    D3DDevice* const device = g_device;
    const int32_t depth = g_screenDrawDepth;
    SetDepthTest(device, 1);
    g_screenDrawDepth = depth - 1;
    device->rasterMode = (device->rasterMode & ~7u) | 2;
    device->dirtyStates |= 0x40;
    if (depth == 1)
        Game_ProcessPendingReset(0);
}

// 0x821CF088
void Render_SetScreenShaders()
{
    D3DDevice* device = g_device;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    SetDepthTest(g_device, 0);
    device = g_device;
    device->vertexDeclaration = g_position2ColourTextureDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, g_vertexShaders[0]);
    D3DDevice_SetPixelShader(g_device, g_textureDiffusePixelShader);
}

// 0x822BC298. Unless already done (g_hasPixelProjection), sets a projection of layout units and the identity view, then
// the main camera's viewport, and rebuilds the view from them.
void Render_SetPixelProjection()
{
    if (g_hasPixelProjection)
        return;
    const float scale = Layout_PixelsPerUnit();
    const float width = static_cast<float>(g_mainCamera.width) / scale;
    const float height = static_cast<float>(g_mainCamera.height) / scale;
    const float inverseWidth = 1.0f / width;
    const float inverseHeight = 1.0f / -height;
    g_hasPixelProjection = 1;
    g_projectionMatrix.r[0] = Vec4{inverseWidth * 2.0f, 0.0f, 0.0f, 0.0f};
    g_projectionMatrix.r[1] = Vec4{0.0f, inverseHeight * 2.0f, 0.0f, 0.0f};
    g_projectionMatrix.r[2] = Vec4{0.0f, 0.0f, -0.0005f, 0.0f}; // flt_8210A300
    g_projectionMatrix.r[3] = Vec4{-(inverseWidth * width), -(inverseHeight * height), 0.5f, 1.0f};
    DrawContext_SetProjection(g_drawContexts[0], &g_projectionMatrix);
    g_viewMatrix = g_identityMatrix;
    DrawContext_SetView(g_drawContexts[0], &g_viewMatrix);
    g_currentCamera->viewportAspect = 1.0f;
    g_currentViewport = D3DViewport{g_mainCamera.viewportX, g_mainCamera.viewportY, g_mainCamera.width,
                                 g_mainCamera.height, g_mainCamera.minZ, g_mainCamera.maxZ};
    g_viewportIsStale = 1;
    D3DDevice_SetViewport(g_device, &g_currentViewport);
    g_viewportIsStale = 0;
    g_viewIsStale = 0;
    g_projectionIsStale = 0;
    Restart_Begin();
    Viewport_ApplyAspect();
    Restart_Finish();
}

// 0x821D6F28. Draws the front end over the frame; with resolve set, the frame is resolved first and the front end's
// copy is drawn over it.
void Frontend_Draw(int32_t pass, bool resolve)
{
    if (!pass && g_frontendOnDraw)
        g_frontendOnDraw(g_frontendContext);
    if (g_app)
    {
        if (resolve)
        {
            const float clear[4] = {0.0f, 0.0f, 0.0f, 0.0f}; // v77
            D3DDevice_Resolve(g_device, 0x300, nullptr, &g_screenTexture, nullptr, 0, 0, clear, 1.0f, 0,
                              nullptr);
        }
        App_DrawScenes(g_app, static_cast<uint32_t>(pass), true);
        if (resolve)
            Frontend_DrawThroughHologramLines();
    }
    if (!pass)
        Transitions_Draw();
    if (g_app)
        App_DrawScenes(g_app, static_cast<uint32_t>(pass), false);
}

// 0x823ADEF8. Resolves the frame with the front end drawn into the large buffer, then draws it over the screen with
// the frame from before it on sampler 0 and the "hologramLines" texture on 2, its v starting at a random offset.
void Frontend_DrawThroughHologramLines()
{
    constexpr uint32_t kTriangleList = 4;
    constexpr uint32_t kViewFormat = 0x18280186;
    struct Vertex
    {
        float x, y;
        float u, v;
        float lineU, lineV;
    };
    D3DTexture current;
    PostProcess_LargeBufferTexture(&current, g_displaySettings.width, g_displaySettings.height, kViewFormat, 0, nullptr);
    D3DDevice_Resolve(g_device, 0, nullptr, &current, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
    D3DDevice_SetPixelShader(g_device, g_pixelShaders[81]); // dword_82E18744
    D3DDevice_SetVertexShader(g_device, g_textureX2VertexShader);
    D3DDevice* device = g_device;
    device->vertexDeclaration = g_position2TextureX2Decl;
    device->dirtyStates |= 0x80000;
    SetDepthTest(g_device, 0);
    device = g_device;
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    D3DDevice_SetAlphaBlendEnable(g_device, 0);
    device = g_device;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    SetDepthTest(g_device, 0);
    device = g_device;
    device->halfPixelOffset |= 1;
    device->dirtyMiscStates |= 1ull << 35;
    SetSamplerAddressModes(g_device, 0, 2, 2);
    D3DDevice_SetSamplerMinFilter(g_device, 0, 1);
    D3DDevice_SetSamplerMagFilter(g_device, 0, 1);
    SetSamplerAddressModes(g_device, 1, 2, 2);
    D3DDevice_SetSamplerMinFilter(g_device, 1, 1);
    D3DDevice_SetSamplerMagFilter(g_device, 1, 1);
    SetSamplerAddressModes(g_device, 2, 2, 0);
    D3DDevice_SetSamplerMinFilter(g_device, 2, 1);
    D3DDevice_SetSamplerMagFilter(g_device, 2, 1);
    D3DDevice_SetTexture(g_device, 0, &g_screenTexture, kSampler0);
    D3DDevice_SetTexture(g_device, 1, &current, kSampler1);
    TextureRecord_BindToSampler(static_cast<const TextureRecord*>(g_hologramLinesTexture), 2);
    D3DDevice_SetVertexShaderConstantF(g_device, 0, &g_identityMatrix.r[0].x, 4, 1ull << 63);

    // Pixel constants 0 to 2: a random low from 0.4 to 0.6, a random high from it plus 0.3 to 1.2 less the low, and
    // (0.4, 0.6, 0, 0), each in every lane it fills.
    const float low = Random_FloatInRangeSeeded(&g_randomSeed, 0.4f, 0.6f);
    const float span = Random_FloatInRangeSeeded(&g_randomSeed, low + 0.3f, 1.2f) - low;
    device = g_device;
    for (float& lane : device->pixelConstant0)
        lane = low;
    device->dirtyPixelConstants |= 1ull << 63;
    device = g_device;
    for (float& lane : device->pixelConstant1)
        lane = span;
    device->dirtyPixelConstants |= 1ull << 63;
    device = g_device;
    device->pixelConstant2[0] = 0.4f;
    device->pixelConstant2[1] = 0.6f;
    device->pixelConstant2[2] = 0.0f;
    device->pixelConstant2[3] = 0.0f;
    device->dirtyPixelConstants |= 1ull << 63;
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    const uint32_t bits = (g_randomSeed & 0x7FFFFF) | 0x3F800000;
    float unit;
    std::memcpy(&unit, &bits, sizeof(unit));
    const float scroll = unit - 1.0f;

    device = g_device;
    if (auto* const vertices = static_cast<Vertex*>(D3DDevice_BeginVertices(device, kTriangleList, 3, sizeof(Vertex))))
    {
        vertices[0] = Vertex{-1.0f, -1.0f, 0.0f, 1.0f, 0.0f, scroll};
        vertices[1] = Vertex{3.0f, -1.0f, 2.0f, 1.0f, 2.0f, scroll};
        vertices[2] = Vertex{-1.0f, 3.0f, 0.0f, -1.0f, 0.0f, scroll + 300.0f};
        device->commandPosition = device->verticesEnd;
    }
    SetDepthTest(g_device, 1);
    device = g_device;
    device->rasterMode = (device->rasterMode & ~7u) | 2;
    device->dirtyStates |= 0x40;
    device = g_device;
    device->halfPixelOffset &= ~1u;
    device->dirtyMiscStates |= 1ull << 35;
    D3DDevice_SetTexture(g_device, 0, nullptr, kSampler0);
    D3DDevice_SetTexture(g_device, 1, nullptr, kSampler1);
}

// 0x8224F2F8. Per shown viewport, FxFog_Render (and the loading screen when it fails) unless
// flt_82D9B9DC to flt_82D9B9E4 are set, the view's offset reaches g_depthOfFieldFadeStart and isUnderwater is clear.
void World_RenderFogAndDepthOfField(GameWorld* world)
{
    for (int32_t viewport = 0; viewport < 2; ++viewport)
    {
        if (!Viewport_SetUpCamera(world, viewport))
            continue;
        bool first = g_depthOfFieldRanges[2] == 0.0f || g_depthOfFieldRanges[3] == 0.0f || g_depthOfFieldRanges[4] == 0.0f;
        if (!first && g_depthOfFieldFadeEnd != g_depthOfFieldFadeStart)
        {
            const Matrix44& view = ViewMatrix(viewport);
            const float offset =
                -(view.r[3].x * view.r[1].x + (view.r[3].z * view.r[1].z + view.r[3].y * view.r[1].y));
            first = offset < g_depthOfFieldFadeStart;
        }
        if (!first && world->environment->isUnderwater[viewport])
            first = true;
        if (first)
        {
            if (!FxFog_Render(world, viewport, &g_screenTexture, &g_depthTexture))
                Render_RestoreSceneColourAndDepth();
        }
        else if (g_environmentConstants.fogAmount > 0.0f)
        {
            DepthOfField_DrawWithFog(viewport, &g_screenTexture, &g_depthTexture);
        }
        else
        {
            DepthOfField_Draw(viewport, &g_screenTexture, &g_depthTexture);
        }
    }
}

// 0x823912A8. While drawsDepthQuad is set, outside split screen and with viewport 0's isUnderwater clear, draws the
// quad at 0x82DA2960 with no pixel shader; isMapShown and drawsDepthQuad are then cleared either way.
void World_DrawDepthQuad(GameWorld* world)
{
    constexpr uint32_t kQuadList = 13;
    static constexpr float kQuad[4][4] = {
        {-0.61f, -0.9f, 0.0f, 0.0f}, {-0.6f, 0.79f, 0.0f, 0.0f}, {0.6f, 0.79f, 0.0f, 0.0f}, {0.61f, -0.9f, 0.0f, 0.0f}};
    if (!CameraSystem_IsSplitScreen() && !world->environment->isUnderwater[0] && world->drawsDepthQuad)
    {
        D3DDevice_SetPixelShader(g_device, nullptr);
        D3DDevice_SetVertexShader(g_device, g_vertexShaders[13]);
        D3DDevice* device = g_device;
        device->vertexDeclaration = g_positionDecl;
        device->dirtyStates |= 0x80000;
        D3DDevice_SetVertexShaderConstantF(g_device, 0, &g_identityMatrix.r[0].x, 4, 1ull << 63);
        if (world->drawsDepthQuad)
        {
            device = g_device;
            if (void* const vertices = D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(kQuad[0])))
            {
                std::memcpy(vertices, kQuad, sizeof(kQuad));
                device->commandPosition = device->verticesEnd;
            }
        }
    }
    world->isMapShown = 0;
    world->drawsDepthQuad = 0;
}

// 0x8231ECD8. Loads the shaders, binds the vertex shader to 8-byte positions and views PostProcess_GetViewportDepth's memory
// as g_ghostBlocksDepthView.
void FxGhostBlocks_Init(GhostBlocksEffect* blocks)
{
    constexpr uint32_t kViewFormat = 0x18280186;
    AssetId vertexId;
    AssetId pixelId;
    NamedAssets_Find("fxGhostBlocksVertexShader", &vertexId);
    NamedAssets_Find("fxGhostBlocksPixelShader", &pixelId);
    void* microcode = Asset_Get(&vertexId, 0);
    blocks->vertexShader = D3DDevice_CreateVertexShader(microcode);
    Asset_Release(microcode);
    microcode = Asset_Get(&pixelId, 0);
    blocks->pixelShader = D3DDevice_CreatePixelShader(microcode);
    Asset_Release(microcode);
    const uint32_t strides[1] = {8};
    D3DVertexDeclaration* const declaration = D3DDevice_CreateVertexDeclaration(kPositionElements);
    D3DVertexShader_Bind(blocks->vertexShader, declaration, strides);
    D3DResource_Release(declaration);
    D3DTexture* const source = PostProcess_GetViewportDepth();
    D3DSurfaceDesc desc;
    D3DTexture_GetLevelDesc(source, 0, &desc);
    const uint32_t base = source->baseAddressWord & ~0xFFFu;
    XGSetTextureHeader(desc.width, desc.height, 1, 0, kViewFormat, 0, 0, 0, desc.width * 4, &g_ghostBlocksDepthView, nullptr,
                       nullptr);
    XGOffsetBaseTextureAddress(&g_ghostBlocksDepthView, base, 0);
    blocks->isRequested = 0;
}

// 0x821BB3F0. While the ghost blocks' flag is set, clears it and draws them over the screen once, with the viewport's
// frame on sampler 0 and g_ghostBlocksDepthView on 1, both filtered with mode 2.
void World_DrawGhostBlocks(GameWorld* world, int32_t viewport)
{
    constexpr uint32_t kRectList = 8;
    GhostBlocksEffect& blocks = world->ghostBlocks;
    D3DDevice* const device = g_device;
    if (!blocks.isRequested)
        return;
    blocks.isRequested = 0;
    D3DDevice_SetTexture(device, 0, PostProcess_GetCurrentViewportCopy(viewport), kSampler0);
    D3DDevice_SetTexture(device, 1, &g_ghostBlocksDepthView, kSampler1);
    SetSamplerAddressModes(device, 0, 2, 2);
    SetSamplerAddressModes(device, 1, 2, 2);
    const uint32_t savedBits0 = device->blendModes & 0x1F;
    const uint32_t savedBit31 = device->blendEnable >> 31;
    const uint32_t savedBits8 = (device->blendModes >> 8) & 0x1F;
    const uint32_t savedBits5 = (device->blendModes >> 5) & 7;
    const uint32_t savedBit30 = (device->blendEnable >> 30) & 1;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSrcBlend(device, 1);
    D3DDevice_SetDestBlend(device, 0);
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 0);
    SetDepthTest(device, 0);
    SetColourWriteEnable(device, 15);
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, blocks.vertexShader);
    D3DDevice_SetPixelShader(device, blocks.pixelShader);
    D3DDevice_DrawVerticesUP(device, kRectList, 3, kScreenCorners, sizeof(kScreenCorners[0]));
    D3DDevice_SetAlphaBlendEnable(device, savedBit31);
    D3DDevice_SetSrcBlend(device, savedBits0);
    D3DDevice_SetDestBlend(device, savedBits8);
    D3DDevice_SetBlendOp(device, savedBits5);
    D3DDevice_SetSeparateAlphaBlendEnable(device, savedBit30);
    SetDepthTest(device, 1);
}

// 0x82319720. The avatar's shadow transform, transposed into vertex and pixel constants 188 to 191: the light's view
// and projection around its bounds, reaching to the first camera's distance within shadowDistanceLow and High.
void World_SetAvatarShadowConstants(GameWorld* world, Entity* avatar)
{
    const float distance = avatar->modelScale * avatar->sphereRadius * avatar->scaleZ;
    Vec4 min;
    Vec4 max;
    Entity_GetScaledLocalBox(avatar, &min, &max);
    int32_t viewport = 0;
    const Camera* camera = nullptr;
    for (int32_t i = 0; i < 2; ++i)
    {
        camera = g_viewportCameras[i];
        if (camera)
        {
            viewport = i;
            break;
        }
    }
    // The Xbox reads the camera unchecked when neither viewport has one.
    const float dx = camera->position.x - camera->lookAt.x;
    const float dy = camera->position.y - camera->lookAt.y;
    const float dz = camera->position.z - camera->lookAt.z;
    const float squared = dx * dx + dy * dy + dz * dz;
    float reach = squared == 0.0f ? squared : std::sqrt(squared);
    reach = reach - world->shadowDistanceLow >= 0.0f ? reach : world->shadowDistanceLow;
    reach = reach - world->shadowDistanceHigh >= 0.0f ? world->shadowDistanceHigh : reach;
    Matrix44 lightView;
    Matrix44 projection;
    Shadow_GetCascadeMatrices(ViewMatrix(viewport), g_cameraFov, Viewport_GetCameraAspect(), distance,
                         g_currentCamera->nearPlane, reach * world->shadowScaleLow, g_environmentConstants.lightDirection, min, max, &lightView,
                         &projection);
    const Matrix44 transform = Matrix44_Transpose(Matrix44_Multiply(lightView, projection));
    D3DDevice_SetVertexShaderConstantF(g_device, 188, &transform.r[0].x, 4, 0x10000);
    D3DDevice_SetPixelShaderConstantF(g_device, 188, &transform.r[0].x, 4, 0x10000);
}

// 0x822670B8. Hands each layer's callback for the viewport the device viewport's edges in clip space.
void Viewport_DrawLayers(int32_t viewport)
{
    const float* const current = g_device->viewport;
    const float x = ViewportEdge(current[0]);
    const float y = ViewportEdge(current[1]);
    const float width = ViewportEdge(current[2]);
    const float height = ViewportEdge(current[3]);
    const auto screenWidth = static_cast<float>(g_displaySettings.width);
    const auto screenHeight = static_cast<float>(g_displaySettings.height);
    const float left = x / screenWidth * 2.0f - 1.0f;
    const float top = y / screenHeight * -2.0f + 1.0f;
    const float right = (width / screenWidth + x / screenWidth) * 2.0f - 1.0f;
    const float bottom = (height / screenHeight + y / screenHeight) * -2.0f + 1.0f;
    for (const auto& layer : g_viewportCallbacks)
    {
        const RenderCallbackSlot& slot = layer[viewport];
        if (slot.draw)
            slot.draw(slot.drawArg, viewport, left, right, top, bottom);
    }
}

// 0x82268A30. In photo mode's state 4, draws g_photoTexture on the photo's quad with no depth surface. The Xbox
// releases the saved depth surface without checking it was set.
void PhotoMode_DrawPhoto(PhotoMode* photo)
{
    constexpr uint32_t kQuadList = 13;
    if (!photo || photo->state != 4)
        return;
    D3DDevice* device = g_device;
    const uint32_t savedBits0 = device->blendModes & 0x1F;
    const uint32_t savedBit31 = device->blendEnable >> 31;
    const uint32_t savedBits8 = (device->blendModes >> 8) & 0x1F;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const uint32_t savedDepthWrite = (device->depthStencil >> 2) & 1;
    const uint32_t savedColourWriteMask = device->colourWriteMask;
    SetSamplerAddressModes(device, 0, 2, 2);
    const D3DViewport full{0, 0, g_displaySettings.width, g_displaySettings.height, 0.0f, 1.0f};
    D3DDevice_SetSamplerMagFilter(g_device, 0, 1);
    D3DDevice_SetSamplerMinFilter(g_device, 0, 1);
    D3DDevice_SetViewport(g_device, &full);
    auto* const depth = static_cast<D3DSurface*>(g_device->depthStencilSurface);
    if (depth)
        D3DResource_AddRef(depth);
    D3DDevice_SetDepthStencilSurface(g_device, nullptr);
    D3DDevice_SetVertexShaderConstantF(g_device, 0, &g_identityMatrix.r[0].x, 4, 1ull << 63);
    D3DDevice_SetAlphaBlendEnable(g_device, 0);
    D3DDevice_SetSeparateAlphaBlendEnable(g_device, 0);
    D3DDevice_SetSrcBlend(g_device, 1);
    D3DDevice_SetDestBlend(g_device, 0);
    device = g_device;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    SetColourWriteEnable(device, 7);
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    SetDepthTest(device, 0);
    D3DDevice_SetClipPlaneEnable(device, 0);
    device = g_device;
    device->vertexDeclaration = g_position2TextureDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, g_textureVertexShader);
    D3DDevice_SetPixelShader(g_device, g_texturePixelShader);
    D3DDevice_SetTexture(g_device, 0, &g_photoTexture, kSampler0);
    D3DDevice_DrawVerticesUP(g_device, kQuadList, 4, g_photoQuad, sizeof(g_photoQuad[0]));
    device = g_device;
    device->depthStencil = (device->depthStencil & ~4u) | (savedDepthWrite << 2);
    device->dirtyStates |= 0x800;
    SetColourWriteEnable(device, savedColourWriteMask);
    device->rasterMode = (device->rasterMode & ~7u) | savedCullMode;
    device->dirtyStates |= 0x40;
    D3DDevice_SetDestBlend(g_device, savedBits8);
    D3DDevice_SetSrcBlend(g_device, savedBits0);
    D3DDevice_SetAlphaBlendEnable(g_device, savedBit31);
    D3DDevice_SetTexture(g_device, 0, nullptr, kSampler0);
    D3DDevice_SetDepthStencilSurface(g_device, depth);
    if (depth)
        D3DResource_Release(depth);
}

// 0x822FF8A0. Loads the chameleon shaders and perturbation texture, binds the vertex shader to 8-byte positions and
// views PostProcess_GetViewportDepth's memory as g_chameleonDepthView.
void ChameleonEffect_Init(ChameleonEffect* part)
{
    constexpr uint32_t kViewFormat = 0x18280186;
    AssetId vertexId;
    AssetId pixelId;
    AssetId textureId;
    NamedAssets_Find("fxChameleonVertexShader", &vertexId);
    NamedAssets_Find("fxChameleonPixelShader", &pixelId);
    NamedAssets_Find("fxChameleonPerturbationTexture", &textureId);
    void* microcode = Asset_Get(&vertexId, 0);
    part->vertexShader = D3DDevice_CreateVertexShader(microcode);
    Asset_Release(microcode);
    microcode = Asset_Get(&pixelId, 0);
    part->pixelShader = D3DDevice_CreatePixelShader(microcode);
    Asset_Release(microcode);
    part->perturbationTexture = static_cast<const TextureAsset*>(Asset_Get(&textureId, 0));
    const uint32_t strides[1] = {8};
    D3DVertexDeclaration* const declaration = D3DDevice_CreateVertexDeclaration(kPositionElements);
    D3DVertexShader_Bind(part->vertexShader, declaration, strides);
    D3DResource_Release(declaration);
    D3DTexture* const source = PostProcess_GetViewportDepth();
    D3DSurfaceDesc desc;
    D3DTexture_GetLevelDesc(source, 0, &desc);
    const uint32_t base = source->baseAddressWord & ~0xFFFu;
    XGSetTextureHeader(desc.width, desc.height, 1, 0, kViewFormat, 0, 0, 0, desc.width * 4, &g_chameleonDepthView, nullptr,
                       nullptr);
    XGOffsetBaseTextureAddress(&g_chameleonDepthView, base, 0);
    for (int32_t i = 0; i < 2; ++i)
    {
        part->isRequested[i] = 0;
        part->isDrawn[i] = 0;
    }
    part->addedBrightness = 0.0f;
    part->strength = 0.0f;
}

// 0x8226D990. Once asked for in the viewport, draws the chameleon effect over it from its frame, the scene,
// g_chameleonDepthView and the perturbation texture; pixel constants 192 and 193 carry its values and the viewport.
void World_DrawChameleonEffect(GameWorld* world, int32_t viewport)
{
    constexpr uint32_t kRectList = 8;
    ChameleonEffect& part = world->chameleon;
    D3DDevice* const device = g_device;
    if (!part.isRequested[viewport] || part.isDrawn[viewport])
        return;
    part.isDrawn[viewport] = 1;
    part.isRequested[viewport] = 0;
    const float x = ViewportEdge(device->viewport[0]);
    const float y = ViewportEdge(device->viewport[1]);
    const float width = ViewportEdge(device->viewport[2]);
    const float height = ViewportEdge(device->viewport[3]);
    const auto screenWidth = static_cast<float>(g_displaySettings.width);
    const auto screenHeight = static_cast<float>(g_displaySettings.height);
    const float constants[8] = {part.strength * 1.5f,      world->clock.time,      part.addedBrightness * 0.4f, 0.0f,
                                width / screenWidth,     height / screenHeight,    x / screenWidth,   y / screenHeight};
    D3DDevice_SetPixelShaderConstantF(device, 192, constants, 2, 0x8000);
    D3DDevice_SetTexture(device, 0, PostProcess_GetCurrentViewportCopy(viewport), kSampler0);
    D3DDevice_SetTexture(device, 1, PostProcess_GetViewportDepth(), kSampler1);
    D3DDevice_SetTexture(device, 2, &g_chameleonDepthView, SamplerBit(2));
    D3DTexture* perturbation = nullptr;
    TextureResource_D3DTexture(part.perturbationTexture, &perturbation);
    D3DDevice_SetTexture(device, 3, perturbation, SamplerBit(3));
    SetSamplerAddressModes(device, 0, 2, 2);
    SetSamplerAddressModes(device, 1, 2, 2);
    SetSamplerAddressModes(device, 2, 2, 2);
    SetSamplerAddressModes(device, 3, 0, 0);
    SetDepthTest(device, 0);
    SetColourWriteEnable(device, 7);
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, part.vertexShader);
    D3DDevice_SetPixelShader(device, part.pixelShader);
    D3DDevice_DrawVerticesUP(device, kRectList, 3, kScreenCorners, sizeof(kScreenCorners[0]));
    SetDepthTest(device, 1);
    SetColourWriteEnable(device, 15);
}
