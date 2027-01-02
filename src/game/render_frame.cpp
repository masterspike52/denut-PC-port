#include "game/render_frame.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <new>
#include <vector>

#include "core/array.h"
#include "core/game_callbacks.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/vector_constants.h"
#include "game/app.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/font_renderer.h"
#include "game/game_hooks.h"
#include "game/game_mode.h"
#include "game/global_shaders.h"
#include "game/graphics_quality.h"
#include "game/klungos_arcade.h"
#include "game/loading_screen.h"
#include "game/occlusion.h"
#include "game/particle_render.h"
#include "game/picture_motion.h"
#include "game/post_process.h"
#include "game/profiles.h"
#include "game/ray_tracing.h"
#include "game/render_passes.h"
#include "game/session.h"
#include "game/tone_mapping.h"
#include "game/transitions.h"
#include "game/water_render.h"
#include "game/world_part_fe8.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "libraries/font_cache.h"
#include "libraries/xui.h"
#include "platform/low_address.h"
#include "platform/platform.h"
#include "render/renderer.h"
#include "scripting/scripts.h"

void (*g_afterRenderHook)(GameWorld* world);      // 0x82E18220
void (*g_afterWorldRenderHook)(GameWorld* world); // 0x82E1821C
int32_t g_billboardCount;                         // 0x82DEFC60
D3DDevice* g_workerDevices[2];                    // 0x82E199A4
D3DTexture* g_shadowMapTextures[2];               // 0x82E199BC
D3DTexture* g_reflectionTexture;                  // 0x82E199E0
D3DSurface* g_shadowTileTarget;                   // 0x82E199C4
D3DTexture* g_farShadowMap;                       // 0x82E199C8
D3DTexture* g_shadowTileTexture;                  // 0x82E199CC
D3DSurface* g_shadowTileCopyTarget;               // 0x82E199D0
D3DTexture* g_rotationNoiseTexture;               // 0x82E199D4
D3DSurface* g_reflectionColourTarget;             // 0x82E199D8
D3DSurface* g_reflectionDepthTarget;              // 0x82E199DC
D3DTexture* g_smallColourTexture; // 0x82E199E4
D3DSurface* g_smallColourTarget; // 0x82E199E8
D3DSurface* g_smallShadowTarget; // 0x82E199EC
int32_t g_renderTargetUsers;     // 0x82E199F0
int32_t g_drawsOverlay;          // 0x82E1811C
TextureRecord* g_overlayTexture; // 0x82E18120
float g_overlayAlpha;            // 0x82DE822C
float g_overlayHigh[2];          // 0x82DE8230
float g_overlayLow[2];           // 0x82DE8238

namespace
{
bool g_isPreparingWorld; // port only: while Game_PrepareWorld draws a frame

// Makes the worker thread the device's owner. Vtable 0x8211E64C, destructor 0x8237C958.
class AcquireDeviceTask : public WorkerTask
{
public:
    explicit AcquireDeviceTask(D3DDevice* device) : device(device) {}
    void Run() override; // 0x8237C9B0
    D3DDevice* device; // 0x28 on the Xbox
};

// The worker gives up the device. Vtable 0x8211E66C.
class ReleaseDeviceTask : public WorkerTask
{
public:
    explicit ReleaseDeviceTask(D3DDevice* device) : device(device) {}
    ~ReleaseDeviceTask() override = default; // 0x8237CBF0, the deleting form
    void Run() override; // 0x8237CC48
    D3DDevice* device; // 0x28 on the Xbox
};

// 0x8237C958 is the deleting form of AcquireDeviceTask's defaulted destructor.

// 0x8237C9B0. The Xbox also reads the thread id once more when ownerThreadId is already set, and drops it.
void AcquireDeviceTask::Run()
{
    device->ownerThreadId = platform::CurrentThreadId();
}

// 0x8237CC48
void ReleaseDeviceTask::Run()
{
    std::atomic_thread_fence(std::memory_order_release);
    device->ownerThreadId = 0;
}
} // namespace

// 0x82379F60. Waits for both workers to go idle, then takes each worker device back onto this thread.
void WorldRenderer_DevicesFromWorkers(WorldRenderer* renderer)
{
    if (renderer->holdsDevices)
        return;
    for (RendererWorker* worker : renderer->workers)
    {
        EmptyTask task;
        WorkerTask_Post(worker, &task);
        WorkerTask_Wait(&task);
    }
    for (int i = 0; i < 2; ++i)
    {
        D3DDevice* const device = g_workerDevices[i];
        ReleaseDeviceTask task(device);
        WorkerTask_Post(renderer->workers[i], &task);
        WorkerTask_Wait(&task);
        device->ownerThreadId = platform::CurrentThreadId();
    }
    renderer->holdsDevices = 1;
}

// 0x8237A050. Hands each worker device back to its worker.
void WorldRenderer_DevicesToWorkers(WorldRenderer* renderer)
{
    if (!renderer->holdsDevices)
        return;
    for (int i = 0; i < 2; ++i)
    {
        D3DDevice* const device = g_workerDevices[i];
        AcquireDeviceTask task(device);
        std::atomic_thread_fence(std::memory_order_release);
        device->ownerThreadId = 0;
        WorkerTask_Post(renderer->workers[i], &task);
        WorkerTask_Wait(&task);
    }
    renderer->holdsDevices = 0;
}

// 0x82379860. The draw-item lists start with room for 10240 items per viewport.
WorldRenderer* WorldRenderer_Init(WorldRenderer* renderer, GameWorld* world)
{
    RendererLights_Init(&renderer->lights);
    renderer->world = world;
    renderer->filledBuffer = -1;
    renderer->holdsDevices = 1;
    renderer->drawnBuffer = -1;
    for (Occlusion*& occlusion : renderer->occlusion)
        occlusion = new Occlusion;

    constexpr uint32_t kQueues[2] = {2, 3};
    for (int i = 0; i < 2; ++i)
    {
        auto* const worker = static_cast<RendererWorker*>(Mem_Alloc(sizeof(RendererWorker)));
        if (worker)
        {
            worker->jobQueue = kQueues[i];
            worker->firstTasks[0] = new EmptyTask;
            worker->firstTasks[1] = new EmptyTask;
            worker->followUpTasks[0] = new EmptyTask;
            worker->followUpTasks[1] = new EmptyTask;
            worker->lastPosted = -1;
            worker->postedBefore = -1;
        }
        renderer->workers[i] = worker;
    }

    for (int i = 0; i < 2; ++i)
    {
        auto* const buffer = static_cast<RendererFrameBuffer*>(Mem_Alloc(sizeof(RendererFrameBuffer)));
        if (buffer)
        {
            RendererLightChanges& lists = buffer->lightChanges;
            lists.handleGrowth = 4;
            lists.knownHandles = static_cast<int32_t*>(Mem_Alloc(4 * sizeof(int32_t)));
            lists.handlesEnd = lists.knownHandles;
            lists.handlesCapacityEnd = lists.knownHandles + 4;
            lists.handleCount = 0;
            lists.lightGrowth = 4;
            lists.changedLights = static_cast<ChangedLight*>(
                Mem_Alloc(4 * sizeof(ChangedLight)));
            lists.lightsEnd = lists.changedLights;
            lists.lightsCapacityEnd = lists.changedLights + 4;
            lists.lightCount = 0;
            buffer->world = nullptr;
            buffer->motion = new PictureMotion{};
        }
        renderer->buffers[i] = buffer;

        auto* const items = static_cast<RendererDrawItems*>(Mem_Alloc(sizeof(RendererDrawItems)));
        if (items)
        {
            items->capacity = 10240;
            for (int viewport = 0; viewport < 2; ++viewport)
            {
                const uint32_t bytes = static_cast<uint32_t>(sizeof(RendererDrawItem)) * items->capacity;
                items->itemCounts[viewport] = 0;
                items->items[viewport] = static_cast<RendererDrawItem*>(Mem_AllocAligned(bytes, 16));
                items->sortBuffers[viewport] = static_cast<RendererDrawItem*>(Mem_AllocAligned(bytes, 16));
            }
        }
        renderer->drawItems[i] = items;

        auto* const balls = static_cast<RendererShadowBalls*>(Mem_Alloc(sizeof(RendererShadowBalls)));
        if (balls)
        {
            balls->ballCounts[0] = 0;
            balls->ballCounts[1] = 0;
        }
        renderer->shadowBalls[i] = balls;
    }

    for (uint32_t i = 0; i < 2; ++i)
    {
        void* const block = Mem_Alloc(sizeof(RendererTargets));
        renderer->targets[i] = block ? RenderTargetsUser_Init(static_cast<RendererTargets*>(block), i) : nullptr;
    }
    for (RenderSpatial*& spatial : renderer->spatials)
    {
        void* const block = Mem_Alloc(sizeof(RenderSpatial));
        spatial = block ? RenderSpatial_Init(static_cast<RenderSpatial*>(block)) : nullptr;
    }

    for (int viewport = 0; viewport < 2; ++viewport)
    {
        renderer->hasTasks[viewport] = 0;
        for (int buffer = 0; buffer < 2; ++buffer)
        {
            renderer->sortPasses[viewport][buffer] = nullptr;
            for (auto& pass : renderer->mapPasses)
                pass[viewport][buffer] = nullptr;
            for (auto& pass : renderer->itemPasses[viewport])
                pass[buffer] = nullptr;
            for (auto& pass : renderer->scenePasses)
                pass[viewport][buffer] = nullptr;
            for (auto& pass : renderer->syncTasks)
            {
                pass[viewport][0][buffer] = nullptr;
                pass[viewport][1][buffer] = nullptr;
            }
            for (auto& pass : renderer->worldPasses)
                pass[viewport][buffer] = nullptr;
        }
    }

    for (int buffer = 0; buffer < 2; ++buffer)
    {
        for (int worker = 0; worker < 2; ++worker)
            renderer->statsTasks[worker][buffer] =
                new RendererStatsTask(renderer->buffers[buffer], renderer->targets[buffer], worker);
    }
    world->drawsShadowTiles = 1;
    WorldRenderer_DevicesToWorkers(renderer);
    return renderer;
}

// 0x82379CD0
void WorldRenderer_Destroy(WorldRenderer* renderer)
{
    WorldRenderer_DevicesFromWorkers(renderer);
    for (RendererWorker* worker : renderer->workers)
    {
        if (!worker)
            continue;
        delete worker->firstTasks[0];
        delete worker->firstTasks[1];
        delete worker->followUpTasks[0];
        delete worker->followUpTasks[1];
        Mem_Free(worker);
    }
    for (int viewport = 0; viewport < 2; ++viewport)
        WorldRenderer_DeleteViewportTasks(renderer, viewport);

    for (int i = 0; i < 2; ++i)
    {
        if (RendererFrameBuffer* const buffer = renderer->buffers[i])
        {
            RendererLightChanges& lists = buffer->lightChanges;
            if (lists.changedLights)
            {
                lists.lightsEnd = lists.changedLights;
                lists.lightCount = 0;
                Mem_Free(lists.changedLights);
            }
            if (lists.knownHandles)
            {
                lists.handlesEnd = lists.knownHandles;
                lists.handleCount = 0;
                Mem_Free(lists.knownHandles);
            }
            delete buffer->motion;
            Mem_Free(buffer);
        }
        if (RendererDrawItems* const items = renderer->drawItems[i])
        {
            for (int viewport = 0; viewport < 2; ++viewport)
            {
                Mem_Free(items->items[viewport]);
                Mem_Free(items->sortBuffers[viewport]);
            }
            Mem_Free(items);
        }
        if (renderer->shadowBalls[i])
            Mem_Free(renderer->shadowBalls[i]);
    }
    for (RendererTargets* targets : renderer->targets)
    {
        if (!targets)
            continue;
        RenderTargetsUser_Destroy(targets);
        Mem_Free(targets);
    }
    for (Occlusion* const occlusion : renderer->occlusion)
        delete occlusion;
    for (RenderSpatial* spatial : renderer->spatials)
    {
        if (!spatial)
            continue;
        for (SpatialGrid* grid : spatial->grids)
        {
            if (!grid)
                continue;
            if (grid->cells)
                Mem_Free(grid->cells);
            Mem_Free(grid);
        }
        if (RenderOcclusionBuffer* const occlusion = spatial->occlusionBuffer)
        {
            if (occlusion->blocks)
                Mem_Free(occlusion->blocks);
            occlusion->blocks = nullptr;
            Mem_Free(occlusion);
        }
        Mem_Free(spatial);
    }
    for (auto& tasks : renderer->statsTasks)
    {
        delete tasks[0];
        delete tasks[1];
    }
    RendererLights_Destroy(&renderer->lights);
}

namespace
{
constexpr uint32_t kDirtySamplerCount = 26;
constexpr int kViewportCount = 2;
constexpr int kNoBuffer = -1;
constexpr uint32_t kJobRunTask = 14; // Jobs_RunPending runs the task in the message's first argument

GameWorld* CurrentWorld()
{
    return g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
}

bool ViewportStarted(const WorldRenderer* renderer, int32_t buffer, int viewport)
{
    return renderer->buffers[buffer]->views[viewport].isStarted != 0;
}

// Waits for a pass's task in the current buffer and runs the commands it recorded.
void RunTask(WorldRenderer* renderer, RendererPass* const (&tasks)[2][2], int viewport)
{
    const int32_t buffer = renderer->drawnBuffer;
    if (buffer == kNoBuffer || !ViewportStarted(renderer, buffer, viewport))
        return;
    RendererPass* task = tasks[viewport][buffer];
    WorkerTask_Wait(task);
    if (RenderCommandBuffer* const* commands = task->commands)
        D3DDevice_RunCommandBuffer(g_device, *commands);
}

void RunTask(WorldRenderer* renderer, int pass, int viewport)
{
    RunTask(renderer, renderer->mapPasses[pass], viewport);
}

// Waits for the task of the drawn buffer; null before the first frame or when the viewport hasn't started.
RendererPass* WaitTask(WorldRenderer* renderer, RendererPass* const (&tasks)[2], int viewport)
{
    const int32_t buffer = renderer->drawnBuffer;
    if (buffer == kNoBuffer || !ViewportStarted(renderer, buffer, viewport))
        return nullptr;
    RendererPass* const task = tasks[buffer];
    WorkerTask_Wait(task);
    return task;
}

// Runs the commands a waited task recorded, if any.
void RunCommands(const RendererPass* task)
{
    if (task && task->commands)
        D3DDevice_RunCommandBuffer(g_device, *task->commands);
}

// The viewport's message with the first draw context, as the scene passes build it.
RenderFrameMessage ViewportMessage(const GameWorld* world, int32_t viewport)
{
    RenderFrameMessage message = {};
    message.drawContext = g_drawContexts[0];
    message.drawMode = 4;
    message.boneSlot = world->frameIndex;
    message.viewport = static_cast<uint32_t>(viewport);
    message.color = Vec4{kVecOne.x, kVecOne.y, kVecOne.z, kVecOne.w};
    return message;
}

// Hands each object on the world's sceneObjects list the message through RenderScenePass.
void PassToObjects(GameWorld* world, const ScenePassMessage& message)
{
    for (WorldLink* link = world->sceneObjects.next; link; link = link->next)
        SceneListObject::FromLink(link)->RenderScenePass(&message);
}

// Runs each viewport's five passes, which the worker tasks recorded last frame.
// D3DDevice_SetShaderGPRAllocation's last two arguments look like a vertex and pixel shader GPR split; they add up to 128.
void RunViewportTasks(WorldRenderer* renderer)
{
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        if (!g_viewportCameras[viewport])
            continue;
        D3DDevice_SetShaderGPRAllocation(g_device, 0, 64, 64);
        RunTask(renderer, 0, viewport);
        D3DDevice_SetShaderGPRAllocation(g_device, 0, 112, 16);
        RunTask(renderer, 1, viewport);
        RunTask(renderer, 2, viewport);
        D3DDevice_SetShaderGPRAllocation(g_device, 0, 88, 40);
        RunTask(renderer, 3, viewport);
        D3DDevice_SetShaderGPRAllocation(g_device, 0, 32, 96);
        RunTask(renderer, 4, viewport);
    }
}

// Counts down the held assets and releases them on the last frame.
void ReleaseHeldAssets()
{
    const int32_t framesLeft = g_heldAssetFrames;
    if (framesLeft <= 0)
        return;
    --g_heldAssetFrames;
    if (framesLeft != 1)
        return;
    for (void*& asset : g_heldAssets)
    {
        if (asset)
        {
            Asset_Release(asset);
            asset = nullptr;
        }
    }
}

void RenderWorldObjects(GameWorld* world)
{
    RenderFrameMessage message = {};
    message.drawContext = g_drawContexts[0];
    message.drawMode = 4;
    message.boneSlot = world->frameIndex;
    message.color = Vec4{kVecOne.x, kVecOne.y, kVecOne.z, kVecOne.w};
    SceneListObject::Link* link = world->sceneObjects.next;
    while (link)
    {
        SceneListObject* object = SceneListObject::FromLink(link);
        link = link->next;
        object->RenderOncePerFrame(&message);
    }
}

// Starts next frame's tasks for each viewport that has none running in either buffer.
void StartViewportTasks(WorldRenderer* renderer)
{
    if (renderer->isOverloaded)
    {
        WorldRenderer_ResetCommandBuffers(renderer);
        WorldRenderer_PostTasks(renderer);
    }
    if (renderer->drawnBuffer == kNoBuffer)
        return;
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        if (!ViewportStarted(renderer, renderer->filledBuffer, viewport) &&
            !ViewportStarted(renderer, renderer->drawnBuffer, viewport))
            WorldRenderer_DeleteViewportTasks(renderer, viewport);
    }
}

// Port only: draws a frame that isn't shown, once wait has passed and the loading screen is ahead. Returns how long to
// wait before the next one, which draws what this one had to leave out, or 0 when that was nothing.
uint32_t DrawHiddenFrame(uint32_t wait, bool isFirst)
{
    constexpr uint32_t kFirstTakesMs = 1000; // or so, as it makes most of what the world needs
    constexpr uint32_t kOthersTakeMs = 34;
    constexpr uint32_t kCopyIntervalMs = 8; // for the GPU to draw the loading screen in
    constexpr uint32_t kRetryIntervalMs = 12;
    constexpr uint32_t kLongestExtraMs = 100;
    constexpr uint32_t kCopyTimeMs = 8;

    // The loading screen's pictures can't be drawn while the world is.
    const uint32_t start = platform::TickCount();
    const uint32_t takes = isFirst ? kFirstTakesMs : kOthersTakeMs;
    uint32_t waited = 0;
    while ((waited < wait || !LoadingScreen_HasTime(takes)) && waited < wait + kLongestExtraMs)
    {
        platform::SleepThread(1);
        LoadingScreen_KeepAlive();
        waited = platform::TickCount() - start;
    }
    render::TakeDrawsLeftOut();

    // An asset loaded by the frame would otherwise draw the loading screen in the middle of it.
    ++g_keepAliveBlockCount;
    g_isPreparingWorld = true;
    render::BeginHidden(kCopyTimeMs);
    Game_RenderFrame();
    const bool areCopiesLeft = render::EndHidden() != 0;
    g_isPreparingWorld = false;
    --g_keepAliveBlockCount;
    if (areCopiesLeft)
        return kCopyIntervalMs;
    return render::TakeDrawsLeftOut() ? kRetryIntervalMs : 0; // pipelines take the other threads a while
}
} // namespace

// 0x821F1460
void Game_RenderFrame()
{
    const bool isLoading = LoadingScreen_ShouldPump();
    render::SetLoads(isLoading);
    if (isLoading && !g_isPreparingWorld && Transitions_CoversPlay())
        DrawHiddenFrame(0, true);
    if ((isLoading && !g_isPreparingWorld) || !g_loadingScreenReady)
        return;

    GameWorld* world = CurrentWorld();
    D3DDevice_DirtySamplerStates(g_device, kDirtySamplerCount);

    int32_t uiPass = 48;
    if ((CurrentWorld() && !world->skyModels->models[0].model && !g_backgroundSkipsColourClear) || g_levelLoadState)
        uiPass = 63;

    Render_ResetDeviceState();
    if (void* fontCache = UISystem_Get()->fontCache)
        FontCache_Update(fontCache);
    g_viewIsStale = 1;
    g_projectionIsStale = 1;
    Restart_Begin();
    Viewport_ApplyAspect();
    Restart_Finish();
    if (CurrentWorld())
        World_FillDrawList(world);
    Hooks_Call(18, 0);

    if (CurrentWorld())
    {
        WorldRenderer* renderer = world->renderer;
        WorldRenderer_BeginFrame(renderer);
        for (int viewport = 0; viewport < kViewportCount; ++viewport)
        {
            if (g_viewportCameras[viewport])
                WorldRenderer_DrawWorldObjects(renderer, viewport);
        }
        RunViewportTasks(renderer);
        ReleaseHeldAssets();
        RenderWorldObjects(world);
    }

    if (world && world->effectManager)
        EffectManager_Update(world->effectManager, world, world->clock.time);
    Hooks_Call(48, 0);
    if (!g_klungoPongScenes && g_app)
        SceneTable_ForEach(g_app->sceneTable, SceneTableEntry_RenderToTexture, g_app);
    // Port only: what moves in Klungo's games only does so with each update.
    const bool isKlungos = g_klungosArcade || g_klungosDLC || g_klungoPongScenes;
    const bool hasPictures =
        CurrentWorld() && !isKlungos && PictureMotion_BeginPicture(g_device, world->renderer);
    if (hasPictures && !g_backgroundSkipsColourClear)
        uiPass = 63; // or each picture would need the screen from before
    Display_BeginFrame(uiPass);
    Viewports_DrawPasses();
    if (CurrentWorld())
        StartViewportTasks(world->renderer);
    Overlay_Draw();
    scripting::Draw();
    Worlds_EndFrame();
    Display_PresentFrame();
    Render_ResetDeviceState();
    if (!g_isPreparingWorld)
        PictureMotion_WaitForNextUpdate(hasPictures);
}

void Game_PrepareWorld()
{
    if (!g_loadingScreenReady)
        return;

    // A load can be over before the wall is in; let go then, it would show both places through its gaps.
    while (g_transitionIsLoading && g_transitionModel && !g_transitionCameIn)
    {
        platform::SleepThread(1);
        LoadingScreen_KeepAlive();
    }
    if (!CurrentWorld())
        return;

    uint32_t wait = 0;
    for (bool isFirst = true; g_transitionIsLoading; isFirst = false)
    {
        wait = DrawHiddenFrame(wait, isFirst);
        if (!wait)
            break;
    }
    LoadingScreen_FinishAhead();
}

// 0x823B8128. Draws each scene whose XUI object is still alive, unless the entry's isRemoved is set.
void SceneTableEntry_RenderToTexture(void* entryData, void*)
{
    const auto* entry = static_cast<const SceneTableEntry*>(entryData);
    if (XuiHandleIsValid(entry->object) && !entry->isRemoved)
        UIScene_RenderToTexture(UIScene_FromObject(entry->object));
}

// 0x821B8920. Steps each updating world's frame counters, from the last slot; the active one also resets per-frame state.
void Worlds_EndFrame()
{
    WorldSlot* active = g_currentWorldSlot;
    g_activeWorldSlot = active;
    for (int i = kWorldSlotCount - 1; i >= 0; --i)
    {
        WorldSlot* slot = &g_worldSlots[i];
        if (!slot->world)
            continue;
        g_currentWorldSlot = slot;
        if (active == slot || slot->runsInBackground)
        {
            GameWorld* world = slot->world;
            world->bufferIndex = world->bufferIndex == 0;
            if (world->state == 1)
            {
                const int32_t depth = world->queuedStateCount;
                if (depth <= 0 || depth >= 4 || world->queuedStates[depth - 1] == 1)
                {
                    world->lastFrameIndex = world->frameIndex;
                    world->frameIndex = static_cast<uint32_t>((static_cast<int32_t>(world->frameIndex) + 1) % 4);
                }
            }
            active = g_activeWorldSlot;
        }
        if (active == slot)
        {
            GameWorld* world = slot->world;
            world->screenQuads->quadCount = 0;
            g_billboardCount = 0;
            g_environmentConstants.lightBoxes = 0;
            if (g_worldHooks.onFrameEnd)
                g_worldHooks.onFrameEnd(world);
            active = g_activeWorldSlot;
        }
    }
    g_currentWorldSlot = active;
    if (g_afterRenderHook)
        g_afterRenderHook(active->world);
}

// 0x82283918. Pass 0 runs with each shown viewport's own projection, which is kept for pass 3; pass 3 then stores it
// with the view and the camera's eye and forward as the viewport's override.
void Viewports_DrawPasses()
{
    GameWorld* const world = CurrentWorld();
    Matrix44 projections[kViewportCount];
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        if (!Viewport_SetUpCamera(world, viewport))
            continue;
        dword_82E1B6C8 = 1;
        Viewport_ApplyAspect();
        Restart_Begin();
        Viewport_ApplyAspect();
        Restart_Finish();
        const ViewportView& slot = g_viewportViews[viewport];
        DrawContext_SetProjection(g_drawContexts[2], slot.isActive ? &slot.projection : &g_projectionMatrix);
        DrawContext_SetView(g_drawContexts[2], slot.isActive ? &slot.view : &g_viewMatrix);
        Viewport_DrawPass(0, viewport);
        Restart_Begin();
        Viewport_ApplyAspect();
        Restart_Finish();
        projections[viewport] = g_projectionMatrix;
    }
    Display_ResolveSceneTextures();
    World_RenderFogAndDepthOfField(world);
    if (g_marksGlow || g_adaptsExposure)
        ToneMapping_Render();
    // Port only: the scene is whole here, and what's drawn from now on is mostly text and signs.
    if (world && (RayTracing_Effects() & render::kRaysForOverhaul))
        D3DDevice_AddSunbeams(g_device);
    if (const EdgeSmoothing smoothing = g_graphicsQuality.edgeSmoothing; world && smoothing != EdgeSmoothing::Off)
        D3DDevice_SmoothEdges(g_device, smoothing == EdgeSmoothing::Smaa);
    if (world && RayTracing_Effects() && g_graphicsQuality.rayView.load() != render::RayView::Off)
        D3DDevice_ShowRays(g_device);
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        if (Viewport_SetUpCamera(world, viewport))
            Viewport_DrawPass(1, viewport);
    }
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        if (Viewport_SetUpCamera(world, viewport))
            Viewport_DrawPass(2, viewport);
    }
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        if (!Viewport_SetUpCamera(world, viewport))
            continue;
        Viewport_DrawPass(3, viewport);
        ViewportView& slot = g_viewportViews[viewport];
        slot.projection = projections[viewport];
        slot.view = g_viewMatrix;
        slot.eye = g_currentCamera ? g_currentCamera->position : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        slot.isActive = 1;
        slot.forward = g_cameraForward;
    }
    Viewport_DrawPass(4, 0);
    Viewport_ClearBars();
}

// 0x822416D8
void Viewport_DrawPass(int32_t pass, int32_t viewport)
{
    constexpr int32_t kLastPassInWorld = 2;
    GameWorld* const world = CurrentWorld();
    if (world)
    {
        const WorldRenderer* const renderer = world->renderer;
        if (pass <= kLastPassInWorld && renderer->drawnBuffer != kNoBuffer)
            PictureMotion_SetView(g_device, renderer->buffers[renderer->drawnBuffer], viewport);
        World_DrawPass(world, pass, viewport);
        D3DDevice_SetMotion(g_device, nullptr);
    }
    else if (pass == 4 && !g_klungoPongScenes)
        Frontend_Draw(0, 0);
    if (g_afterWorldRenderHook)
        g_afterWorldRenderHook(world);
}

// 0x8223B520
bool Viewport_SetUpCamera(GameWorld* world, int32_t viewport)
{
    if (!g_isViewportUsed[viewport])
        return false;
    Camera* const camera = g_viewportCameras[viewport];
    return Camera_MakeCurrent(world, viewport, camera, 0) && Camera_FitDepthToWorld(world, viewport, camera);
}

// 0x82208D10. Bars at the sides then at the top and bottom; the Xbox takes the camera's x, not its y, from the bottom
// bar's top.
void Viewport_ClearBars()
{
    const float aspect = Viewport_GetCameraAspect();
    const float target = Viewport_GetDisplayAspect();
    Viewport_ApplyAspect();
    if (aspect == target)
        return;
    const D3DViewport full{0, 0, g_displaySettings.width, g_displaySettings.height, 0.0f, 1.0f};
    D3DDevice_SetViewport(g_device, &full);
    const D3DViewport& fitted = g_currentViewport;
    if (fitted.x)
    {
        const Camera* const camera = g_currentCamera;
        const auto x = static_cast<int32_t>(fitted.x);
        const auto left = static_cast<int32_t>(camera->viewportX);
        const D3DRect bars[2] = {
            {0, 0, x - left, static_cast<int32_t>(camera->height)},
            {static_cast<int32_t>(fitted.width) - left + x, 0, static_cast<int32_t>(camera->width),
             static_cast<int32_t>(camera->height)}};
        D3DDevice_Clear(g_device, 2, bars, 15, 0, 0.0f, fitted.x, false);
    }
    if (fitted.y)
    {
        const Camera* const camera = g_currentCamera;
        const auto y = static_cast<int32_t>(fitted.y);
        const auto top = static_cast<int32_t>(camera->viewportY);
        const D3DRect bars[2] = {
            {0, 0, static_cast<int32_t>(camera->width), y - top},
            {0, static_cast<int32_t>(fitted.height) - static_cast<int32_t>(camera->viewportX) + y,
             static_cast<int32_t>(camera->width), static_cast<int32_t>(camera->height)}};
        D3DDevice_Clear(g_device, 2, bars, 15, 0, 0.0f, static_cast<uint32_t>(y - top), false);
    }
}

// 0x8237C848. The Xbox's event is manual reset.
WorkerTask::WorkerTask()
{
    done = platform::CreateManualResetEvent();
    start = 0;
    end = 0;
}

// 0x8237C910
// 0x8237C8B8 is its deleting form.
WorkerTask::~WorkerTask()
{
    platform::DestroyEvent(done);
    done = nullptr;
}

// 0x821F3A98. Waits for the task, then keeps how long its Run took, in microseconds.
void WorkerTask_Wait(WorkerTask* task)
{
    platform::WaitEvent(task->done);
    const double ticksPerMicrosecond = static_cast<double>(platform::QueryFrequency()) * 0.000001;
    task->runTime = static_cast<double>(task->end) * (1.0 / ticksPerMicrosecond) -
                  static_cast<double>(task->start) * (1.0 / ticksPerMicrosecond);
}

// 0x8220F578
void WorkerTask_Post(RendererWorker* worker, WorkerTask* task)
{
    platform::ResetEvent(task->done);
    Job_Post(kJobRunTask, worker->jobQueue, reinterpret_cast<uintptr_t>(task));
}

// 0x8221A110
WorldDrawEntry* WorldDrawList_AddEntry(WorldDrawList* list)
{
    WorldDrawEntry* entry = &list->entries[list->entryCount++];
    std::memset(entry, 0, sizeof(*entry));
    Matrix44* matrix = &list->matrices[list->matrixCount++];
    entry->frameCount = 1;
    entry->boxIndex = -1;
    entry->frames = matrix;
    entry->matrix = matrix;
    return entry;
}

// 0x82227550. Empties the world's current draw list, then has each object on its 0x7FC list fill it.
void World_FillDrawList(GameWorld* world)
{
    WorldDrawList* list = world->drawLists[world->bufferIndex];
    list->entryCount = 0;
    list->matrixCount = 0;
    void* perSlot[2];
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        const Profile* player = Session_GetLocalPlayerInSlot(slot, false);
        perSlot[slot] = player && !player->isAI && static_cast<uint32_t>(player->padIndex) < 4
                            ? world->players[player->padIndex].entity
                            : nullptr;
    }
    for (WorldObjectEntry* entry = InlineArray_Begin<WorldObjectEntry>(world->objects);
         entry < InlineArray_End<WorldObjectEntry>(world->objects); ++entry)
        entry->object->AddToDrawList(perSlot, list);
}

// 0x821CE958. Swaps the buffers and sets up the new one's items for each active viewport.
void WorldRenderer_BeginFrame(WorldRenderer* renderer)
{
    renderer->isOverloaded = 0;
    renderer->drawnBuffer = renderer->filledBuffer;
    renderer->filledBuffer = (renderer->filledBuffer + 1) % 2;
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        if (renderer->drawnBuffer != kNoBuffer &&
            renderer->buffers[renderer->filledBuffer]->workerStats[viewport].drawCalls > 7000)
            renderer->isOverloaded = 1;
    }
    RendererFrameBuffer_Fill(renderer->buffers[renderer->filledBuffer], renderer->world, &renderer->lights);
    PictureMotion_NoteViews(renderer);

    RendererDrawItems* items = renderer->drawItems[renderer->filledBuffer];
    GameWorld* world = renderer->world;
    items->drawList = world->drawLists[world->bufferIndex];
    const int32_t count = items->drawList->entryCount;
    items->itemCounts[0] = 0;
    items->itemCounts[1] = 0;
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        if (!g_viewportCameras[viewport])
            continue;
        for (int32_t i = 0; i < count; ++i)
        {
            RendererDrawItem* item = &items->items[viewport][items->itemCounts[viewport]];
            item->isInShadowTile = 1;
            item->entry = &items->drawList->entries[i];
            item->isInFirstCascade = 1;
            item->isInSecondCascade = 1;
            item->isInView = 1;
            item->sortKey = 0;
            ++items->itemCounts[viewport];
        }
    }

    uint8_t started[kViewportCount] = {};
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        if (renderer->buffers[renderer->filledBuffer]->views[viewport].isStarted)
        {
            started[viewport] = 1;
            WorldRenderer_CreatePasses(renderer, viewport);
        }
    }
    RendererTargets_SetStartedViewports(renderer->targets[renderer->filledBuffer], started);
    if (!renderer->isOverloaded)
        WorldRenderer_PostTasks(renderer);
}

// 0x821D4878. Runs the viewport's pass over the world's objects from the current buffer.
void WorldRenderer_DrawWorldObjects(WorldRenderer* renderer, int32_t viewport)
{
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 40, 88);
    RunTask(renderer, renderer->worldPasses[0], viewport);
}

// 0x821D4938
void WorldRenderer_DrawSecondObjectGroup(WorldRenderer* renderer, int32_t viewport)
{
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 40, 88);
    RunTask(renderer, renderer->worldPasses[3], viewport);
}

// 0x822533B0
void WorldRenderer_DrawThirdObjectGroup(WorldRenderer* renderer, int32_t viewport)
{
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 40, 88);
    RunTask(renderer, renderer->worldPasses[4], viewport);
}

// 0x82243DE0. Resolves the viewport's frame, then runs its last worldPasses task.
void World_DrawBloomObjectGroup(GameWorld* world, int32_t viewport)
{
    D3DRect rect;
    Viewport_GetSplitScreenPixelRect(static_cast<uint32_t>(viewport), &rect, PostProcess_GetCurrentViewportCopy(viewport));
    D3DDevice_Resolve(g_device, 0, &rect, PostProcess_GetCurrentViewportCopy(viewport), nullptr, 0, 0, nullptr, 1.0f, 0,
                      nullptr);
    WorldRenderer* const renderer = world->renderer;
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 32, 96);
    RunTask(renderer, renderer->worldPasses[5], viewport);
}

// 0x82244160. Posts each worker's next task, the per-viewport work, then each worker's buffer and follow-up tasks.
void WorldRenderer_PostTasks(WorldRenderer* renderer)
{
    for (RendererWorker* worker : renderer->workers)
    {
        const int32_t last = worker->lastPosted;
        worker->postedBefore = last;
        worker->lastPosted = last == -1 ? 0 : 1 - last;
        WorkerTask_Post(worker, worker->firstTasks[worker->lastPosted]);
    }
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        if (g_viewportCameras[viewport])
            WorldRenderer_PostViewportTasks(renderer, viewport);
    }
    for (int i = 0; i < 2; ++i)
        WorkerTask_Post(renderer->workers[i], renderer->statsTasks[i][renderer->filledBuffer]);
    for (RendererWorker* worker : renderer->workers)
        WorkerTask_Post(worker, worker->followUpTasks[worker->lastPosted]);
}

// 0x82284400. Draws the overlay texture fitted to its width, centred vertically, tinted by its alpha.
void Overlay_Draw()
{
    if (!g_drawsOverlay)
        return;
    TextureRecord_BindToSampler(g_overlayTexture, 0);
    D3DDevice* device = g_device;
    const uint32_t width = static_cast<uint32_t>(static_cast<int64_t>(g_overlayHigh[0] - g_overlayLow[0]));
    D3DViewport saved;
    saved.x = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[0]));
    saved.y = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[1]));
    saved.width = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[2]));
    saved.height = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[3]));
    saved.minZ = device->viewport[4];
    saved.maxZ = device->viewport[5];

    const int32_t textureWidth = TextureRecord_GetWidth(g_overlayTexture);
    const int32_t textureHeight = TextureRecord_GetHeight(g_overlayTexture);
    const uint32_t height = static_cast<uint32_t>(static_cast<int64_t>(
        static_cast<float>(textureHeight) / static_cast<float>(textureWidth) * static_cast<float>(width)));
    D3DViewport viewport;
    viewport.x = static_cast<uint32_t>(static_cast<int64_t>(g_overlayLow[0]));
    viewport.y = static_cast<uint32_t>(
        static_cast<int64_t>(static_cast<float>(g_displaySettings.height - height) * 0.5f));
    viewport.width = width;
    viewport.height = height;
    viewport.minZ = 1.0f;
    viewport.maxZ = 0.0f;
    D3DDevice_SetViewport(g_device, &viewport);
    D3DDevice_SetVertexShader(g_device, g_textureVertexShader);
    D3DDevice_SetPixelShader(g_device, g_textureConstantPixelShader);

    device = g_device;
    device->pixelConstant0[0] = 1.0f;
    device->pixelConstant0[1] = 1.0f;
    device->pixelConstant0[2] = 1.0f;
    device->pixelConstant0[3] = g_overlayAlpha;
    device->dirtyPixelConstants |= 1ull << 63;
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    device = g_device;
    device->colourWriteMask = 7;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? 7u : 0u);
    device->dirtyStates |= 1ull << 37;
    Render_DrawFullscreenTriangleUnitUV(width, height, g_device);
    device = g_device;
    device->colourWriteMask = 15;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? 15u : 0u);
    device->dirtyStates |= 1ull << 37;
    D3DDevice_SetViewport(g_device, &saved);
    g_drawsOverlay = 0;
}

namespace
{
constexpr uint32_t kShadowTileSize = 512; // on the Xbox, as the next two
constexpr uint32_t kShadowMapSize = 1024;
constexpr uint32_t kFarShadowMapSize = 2048;
uint32_t s_wantedShadowScale = 1; // what g_shadowScale was made for, which there may not have been room for
} // namespace

uint32_t g_shadowScale = 1;

// 0x82267458. When the started viewports change, remakes their surfaces and the texture headers placed over
// g_shadowMapTextures; with two viewports the second's sit one surface's EDRAM size further in.
void RendererTargets_SetStartedViewports(RendererTargets* targets, const uint8_t* started)
{
    constexpr uint32_t kShadowFormat = 0x2D200196;
    int32_t count = 0;
    bool changed = false;
    for (int viewport = 0; viewport < 2; ++viewport)
    {
        if (started[viewport])
            ++count;
        if (started[viewport] != targets->startedViewports[viewport])
            changed = true;
    }
    if (targets->startedCount == count && !changed)
        return;

    for (int viewport = 0; viewport < 2; ++viewport)
    {
        targets->startedViewports[viewport] = started[viewport];
        for (int i = 0; i < 2; ++i)
        {
            if (targets->shadowSurfaces[viewport][i])
            {
                D3DResource_Release(targets->shadowSurfaces[viewport][i]);
                targets->shadowSurfaces[viewport][i] = nullptr;
            }
            if (targets->shadowTextures[viewport][i])
            {
                Mem_Free(targets->shadowTextures[viewport][i]);
                targets->shadowTextures[viewport][i] = nullptr;
            }
        }
    }
    targets->startedCount = count;
    if (!count)
        return;

    for (int viewport = 0; viewport < 2; ++viewport)
    {
        if (!started[viewport])
            continue;
        for (int i = 0; i < 2; ++i)
        {
            const uint32_t size = (count == 1 ? (i == 0 ? 1024 : 768) : 512) * g_shadowScale;
            uint32_t stride = 0;
            if (count != 1)
            {
                // The EDRAM tiles of one surface, rounded down to 4 KB and then one 4 KB page added.
                const uint32_t tiles = ((size + 0x4F) / 0x50 * 0x50) * ((size + 0xF) & ~0xFu) * 4 / 0x1400;
                const int32_t bytes = static_cast<int32_t>(tiles * 0x1400);
                stride = static_cast<uint32_t>(bytes - bytes % 0x1000 + 0x1000);
            }
            D3DSurfaceParameters parameters = {};
            targets->shadowSurfaces[viewport][i] = D3DDevice_CreateSurface(size, size, kShadowFormat, 0, &parameters);
            auto* texture = static_cast<D3DTexture*>(Mem_Alloc(sizeof(D3DTexture)));
            XGSetTextureHeaderEx(size, size, 1, 0, kShadowFormat, 0, 0, 0, 0, 0, texture, nullptr, nullptr);
            const uint32_t base = (g_shadowMapTextures[i]->baseAddressWord & 0xFFFFF000u) + stride * viewport;
            XGOffsetResourceAddress(texture, platform::LowPointer(base));
            targets->shadowTextures[viewport][i] = texture;
        }
    }
}

namespace
{
constexpr uint32_t kTargetShadowFormat = 0x2D200196;
constexpr uint32_t kTargetColourFormat = 0x18280186;

D3DTexture* CreatePlainTexture(uint32_t width, uint32_t height, uint32_t format)
{
    return D3DDevice_CreateTexture(width, height, 1, 1, 0, format, 0, 3);
}

void ReleaseSurface(D3DSurface*& surface)
{
    if (!surface)
        return;
    D3DResource_Release(surface);
    surface = nullptr;
}

void FreeHeader(D3DTexture*& header)
{
    if (!header)
        return;
    Mem_Free(header);
    header = nullptr;
}

// A texture that an option changed the size of. The workers have recorded each world's next frame with it by then.
struct OldTexture
{
    D3DTexture* texture;
    int32_t recorded[kWorldSlotCount]; // each world's buffer that has to be drawn first, or kNoBuffer
};

std::vector<OldTexture> s_oldTextures;

bool IsDrawn(const OldTexture& old)
{
    for (int i = 0; i < kWorldSlotCount; ++i)
    {
        const GameWorld* const world = g_worldSlots[i].world;
        if (old.recorded[i] != kNoBuffer && world && world->renderer && world->renderer->drawnBuffer != old.recorded[i])
            return false;
    }
    return true;
}

void ReleaseOnceDrawn(D3DTexture*& texture)
{
    if (!texture)
        return;
    OldTexture old{texture, {}};
    for (int i = 0; i < kWorldSlotCount; ++i)
    {
        const GameWorld* const world = g_worldSlots[i].world;
        old.recorded[i] = world && world->renderer ? world->renderer->filledBuffer : kNoBuffer;
    }
    s_oldTextures.push_back(old);
    texture = nullptr;
}

void ReleaseDrawnTextures(bool all)
{
    for (size_t i = s_oldTextures.size(); i-- > 0;)
    {
        if (!all && !IsDrawn(s_oldTextures[i]))
            continue;
        Resource_UnbindAndRelease(&s_oldTextures[i].texture);
        s_oldTextures.erase(s_oldTextures.begin() + static_cast<ptrdiff_t>(i));
    }
}

uint32_t WantedShadowScale()
{
    const uint32_t chosen = g_graphicsQuality.shadowScale;
    return chosen ? chosen : (g_displaySettings.height + kLayoutHeight - 1) / kLayoutHeight;
}

// The part of the Xbox's code that makes the shadows' targets, which the graphics options change the size of.
void CreateShadowTargets()
{
    const D3DSurfaceParameters parameters = {};
    if (!g_farShadowMap)
    {
        s_wantedShadowScale = WantedShadowScale();
        for (g_shadowScale = s_wantedShadowScale; g_shadowScale; --g_shadowScale)
        {
            const uint32_t size = kShadowMapSize * g_shadowScale;
            const uint32_t farSize = kFarShadowMapSize * g_shadowScale;
            g_shadowMapTextures[0] = CreatePlainTexture(size, size, kTargetShadowFormat);
            g_farShadowMap = CreatePlainTexture(farSize, farSize, 0x2DA2AB5E);
            if ((g_shadowMapTextures[0] && g_farShadowMap) || g_shadowScale == 1)
                break;
            if (g_shadowMapTextures[0])
                Resource_UnbindAndRelease(&g_shadowMapTextures[0]);
        }
    }
    if (!g_shadowMapTextures[1])
    {
        g_shadowMapTextures[1] = static_cast<D3DTexture*>(Mem_Alloc(sizeof(D3DTexture)));
        const uint32_t size = kShadowMapSize * g_shadowScale;
        D3DTexture header;
        std::memcpy(g_shadowMapTextures[1], PostProcess_LargeBufferTexture(&header, size, size, kTargetShadowFormat, 0, nullptr),
                    sizeof(D3DTexture));
    }
    const uint32_t tileSize = kShadowTileSize * g_shadowScale;
    if (!g_shadowTileTarget)
        g_shadowTileTarget = D3DDevice_CreateSurface(tileSize, tileSize, kTargetShadowFormat, 0, &parameters);
    if (!g_shadowTileTexture)
    {
        g_shadowTileTexture = static_cast<D3DTexture*>(Mem_Alloc(sizeof(D3DTexture)));
        XGSetTextureHeaderEx(tileSize, tileSize, 1, 0x200, kTargetShadowFormat, 0, 0, 0, 0, 0, g_shadowTileTexture, nullptr,
                             nullptr);
        XGOffsetResourceAddress(g_shadowTileTexture,
                                platform::LowPointer(g_shadowMapTextures[0]->baseAddressWord & 0xFFFFF000u));
    }
    if (!g_shadowTileCopyTarget)
        g_shadowTileCopyTarget = D3DDevice_CreateSurface(tileSize, tileSize, 0x2D22AB9F, 0, &parameters);
}

void ReleaseShadowTargets()
{
    ReleaseOnceDrawn(g_shadowMapTextures[0]);
    FreeHeader(g_shadowMapTextures[1]);
    ReleaseSurface(g_shadowTileTarget);
    ReleaseOnceDrawn(g_farShadowMap);
    FreeHeader(g_shadowTileTexture);
    ReleaseSurface(g_shadowTileCopyTarget);
}

// The same for the water's reflections, 320 by 180 at the Xbox's size of the picture. Rays have at least as many texels
// for them as for the light.
void GetReflectionSize(uint32_t* width, uint32_t* height)
{
    uint32_t share = g_graphicsQuality.reflectionShare;
    if (RayTracing_Effects() & render::kRaysForWater)
        share = std::min(share, g_graphicsQuality.rayQuality.load() == render::RayQuality::High ? 1u : 2u);
    *width = g_displaySettings.width / share;
    *height = g_displaySettings.height / share;
}

void CreateReflectionTargets()
{
    uint32_t width = 0;
    uint32_t height = 0;
    GetReflectionSize(&width, &height);
    D3DSurfaceParameters parameters = {};
    if (!g_reflectionColourTarget)
        g_reflectionColourTarget = D3DDevice_CreateSurface(width, height, kTargetColourFormat, 2, &parameters);
    if (!g_reflectionDepthTarget)
    {
        parameters.base += EdramTiles(width, height, kTargetColourFormat, 2);
        g_reflectionDepthTarget = D3DDevice_CreateSurface(width, height, 0x1A220197, 2, &parameters);
    }
    if (!g_reflectionTexture)
        g_reflectionTexture = CreatePlainTexture(width, height, kTargetColourFormat);
}

void ReleaseReflectionTargets()
{
    ReleaseSurface(g_reflectionColourTarget);
    ReleaseSurface(g_reflectionDepthTarget);
    ReleaseOnceDrawn(g_reflectionTexture);
}

// The world is drawn into the far map again over the next frames, and until then nothing in it shades anything.
void ClearFarShadowMap()
{
    const Vec4 farthest{1.0f, 1.0f, 1.0f, 1.0f};
    D3DDevice_SetRenderTarget(g_device, 0, g_shadowTileCopyTarget);
    D3DDevice_ClearF(g_device, 1, nullptr, &farthest, 0.0f, 0);
    const auto size = static_cast<int32_t>(kShadowTileSize * g_shadowScale);
    const D3DRect source{0, 0, size, size};
    constexpr int32_t kTiles = kFarShadowMapSize / kShadowTileSize;
    for (int32_t i = 0; i < kTiles * kTiles; ++i)
    {
        const int32_t point[2] = {i % kTiles * size, i / kTiles * size};
        D3DDevice_Resolve(g_device, 0, &source, g_farShadowMap, point, 0, 0, nullptr, 0.0f, 0, nullptr);
    }
    D3DDevice_SetRenderTarget(g_device, 0, g_screenColourTarget);
}
} // namespace

void RenderTargets_WaitForWorkers()
{
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (!slot.world || !slot.world->renderer)
            continue;
        for (RendererWorker* const worker : slot.world->renderer->workers)
        {
            EmptyTask fence;
            WorkerTask_Post(worker, &fence);
            WorkerTask_Wait(&fence);
        }
    }
}

void RenderTargets_FollowOptions()
{
    if (!g_renderTargetUsers)
        return;
    ReleaseDrawnTextures(false);
    uint32_t width = 0;
    uint32_t height = 0;
    GetReflectionSize(&width, &height);
    D3DSurfaceDesc reflection;
    D3DTexture_GetLevelDesc(g_reflectionTexture, 0, &reflection);
    const bool fitsReflections = reflection.width == width && reflection.height == height;
    const bool fitsShadows = s_wantedShadowScale == WantedShadowScale();
    if (fitsReflections && fitsShadows)
        return;

    D3DDevice_BlockUntilIdle(g_device);
    RenderTargets_WaitForWorkers();
    Device_UnbindTextures(g_device);
    if (!fitsReflections)
    {
        ReleaseReflectionTargets();
        CreateReflectionTargets();
    }
    if (fitsShadows)
        return;
    constexpr uint8_t kNoneStarted[2] = {0, 0};
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (!slot.world || !slot.world->renderer)
            continue;
        for (RendererTargets* const targets : slot.world->renderer->targets)
            RendererTargets_SetStartedViewports(targets, kNoneStarted); // which are made again with the next frame
        slot.world->drawsShadowTiles = 1;
        slot.world->shadowTileColumn = 0;
        slot.world->shadowTileRow = 0;
    }
    ReleaseShadowTargets();
    CreateShadowTargets();
    ClearFarShadowMap();
}

// 0x8237BF58
RendererTargets* RenderTargetsUser_Init(RendererTargets* targets, uint32_t index)
{
    targets->bufferIndex = index;
    for (D3DDevice*& device : g_workerDevices)
    {
        if (!device)
            Direct3D_CreateDevice(0, 2, nullptr, 0, nullptr, &device);
    }
    for (RenderMemoryPool*& pool : g_workerPools)
    {
        if (!pool)
        {
            void* const block = Mem_Alloc(sizeof(RenderMemoryPool));
            pool = block ? RenderMemoryPool_Init(static_cast<RenderMemoryPool*>(block)) : nullptr;
        }
    }
    for (int i = 0; i < 2; ++i)
    {
        if (!g_workerContexts[i])
            g_workerContexts[i] = DrawContext_Create(g_workerDevices[i]);
    }
    CreateShadowTargets();
    if (!g_rotationNoiseTexture)
    {
        g_rotationNoiseTexture = CreatePlainTexture(32, 32, 0x2D200199);
        RotationNoise_Fill();
    }
    CreateReflectionTargets();
    if (!g_smallColourTexture)
        g_smallColourTexture = CreatePlainTexture(64, 64, kTargetColourFormat);
    if (!g_smallColourTarget)
        g_smallColourTarget = D3DDevice_CreateSurface(256, 256, kTargetColourFormat, 0, nullptr);
    if (!g_smallShadowTarget)
        g_smallShadowTarget = D3DDevice_CreateSurface(256, 256, kTargetShadowFormat, 0, nullptr);
    for (int viewport = 0; viewport < 2; ++viewport)
    {
        for (int i = 0; i < 2; ++i)
        {
            targets->shadowSurfaces[viewport][i] = nullptr;
            targets->shadowTextures[viewport][i] = nullptr;
        }
    }
    targets->startedCount = 0;
    targets->startedViewports[0] = 0;
    targets->startedViewports[1] = 0;
    ++g_renderTargetUsers;
    return targets;
}

// 0x8237C3B8. The Xbox reads the thread id once more when a device's owner is already set, and drops it.
void RenderTargetsUser_Destroy(RendererTargets* targets)
{
    const uint8_t started[2] = {0, 0};
    RendererTargets_SetStartedViewports(targets, started);
    if (g_renderTargetUsers-- != 1)
        return;

    for (D3DDevice*& device : g_workerDevices)
    {
        if (!device)
            continue;
        device->ownerThreadId = platform::CurrentThreadId();
        D3DDevice_Release(device);
        device = nullptr;
    }
    for (RenderMemoryPool*& pool : g_workerPools)
    {
        if (!pool)
            continue;
        if (pool->blocks)
        {
            const uint32_t count = Array_Count(pool->blocks);
            for (uint32_t i = 0; i < count; ++i)
            {
                RenderMemoryBlock* const block =
                    *reinterpret_cast<RenderMemoryBlock**>(pool->blocks->begin + pool->blocks->elementSize * i);
                if (!block)
                    continue;
                if (block->segments)
                {
                    Mem_Free(block->segments);
                    block->segments = nullptr;
                }
                if (block->freeSegments)
                {
                    Mem_Free(block->freeSegments);
                    block->freeSegments = nullptr;
                }
                if (block->memory)
                {
                    platform::PhysicalFree(block->memory);
                    block->memory = nullptr;
                }
                Mem_Free(block);
            }
            Mem_Free(pool->blocks);
            pool->blocks = nullptr;
        }
        Mem_Free(pool);
        pool = nullptr;
    }
    for (DrawContext*& context : g_workerContexts)
    {
        if (context)
        {
            Mem_Free(context);
            context = nullptr;
        }
    }
    ReleaseShadowTargets();
    if (g_rotationNoiseTexture)
        Resource_UnbindAndRelease(&g_rotationNoiseTexture);
    ReleaseReflectionTargets();
    ReleaseDrawnTextures(true);
    if (g_smallColourTexture)
        Resource_UnbindAndRelease(&g_smallColourTexture);
    ReleaseSurface(g_smallColourTarget);
    ReleaseSurface(g_smallShadowTarget);
}

// 0x8237C6B8. The buffer is 4 MB though only its first 4 KB are written.
void RotationNoise_Fill()
{
    auto* const noise = static_cast<uint16_t*>(Mem_Alloc(0x400000));
    uint16_t* out = noise;
    for (int i = 0; i < 1024; ++i)
    {
        g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
        const float unit = std::bit_cast<float>((g_randomSeed & 0x7FFFFF) | 0x3F800000) - 1.0f;
        const float angle = unit * 6.2831855f - 3.1415927f;
        const float sine = (static_cast<float>(std::sin(angle)) + 1.0f) * 0.5f;
        const float cosine = (static_cast<float>(std::cos(angle)) + 1.0f) * 0.5f;
        out[0] = static_cast<uint16_t>(static_cast<int64_t>(cosine * 65535.0f));
        out[1] = static_cast<uint16_t>(static_cast<int64_t>(sine * 65535.0f));
        out += 2;
    }
    const D3DRect rect{0, 0, 32, 32};
    D3DTexture* const texture = g_rotationNoiseTexture;
    XGTextureDesc desc;
    D3DTexture_WriteLevel(texture, 0, &desc);
    void* data = nullptr;
    uint32_t pitch = 0;
    uint32_t layout[2] = {};
    D3DTexture_LockLevel(texture, 0, 0, 0x1000, &data, &pitch, &layout[0], &layout[1]);
    XGTileSurface(data, pitch / desc.bytesPerBlock, desc.heightInBlocks, nullptr, noise, 128, &rect,
                                  desc.bytesPerBlock);
    D3DResource_Unlock(texture, texture->baseAddressWord & 0xFFFFF000u, texture->mipAddressWord & 0xFFFFF000u);
    Mem_Free(noise);
}

// 0x822313A0. Posts the viewport's tasks for the buffer being filled, in the order the workers run them.
void WorldRenderer_PostViewportTasks(WorldRenderer* renderer, int32_t viewport)
{
    const int32_t buffer = renderer->filledBuffer;
    RendererWorker* const first = renderer->workers[0];
    RendererWorker* const second = renderer->workers[1];
    // Port only: both fences go first. The Xbox posts the first worker's wait before the second's fence is reset, so
    // it can start the frame while the second is still in the one before, which the occlusion's lists can't have.
    for (int item = 0; item < 2; ++item)
        WorkerTask_Post(renderer->workers[item], renderer->syncTasks[2][viewport][item][buffer]);
    for (int item = 0; item < 2; ++item)
        WorkerTask_Post(renderer->workers[item], renderer->syncTasks[1][viewport][item][buffer]);
    WorkerTask_Post(first, renderer->worldPasses[0][viewport][buffer]);
    WorkerTask_Post(first, renderer->sortPasses[viewport][buffer]);
    for (int item = 0; item < 2; ++item)
        WorkerTask_Post(renderer->workers[item], renderer->syncTasks[0][viewport][item][buffer]);
    WorkerTask_Post(first, renderer->mapPasses[0][viewport][buffer]);
    for (int pass = 0; pass < 3; ++pass)
        WorkerTask_Post(second, renderer->itemPasses[viewport][pass][buffer]);
    for (int pass = 1; pass <= 2; ++pass)
        WorkerTask_Post(first, renderer->mapPasses[pass][viewport][buffer]);
    WorkerTask_Post(first, renderer->mapPasses[4][viewport][buffer]);
    WorkerTask_Post(first, renderer->mapPasses[3][viewport][buffer]);
    WorkerTask_Post(first, renderer->scenePasses[0][viewport][buffer]);
    WorkerTask_Post(first, renderer->scenePasses[2][viewport][buffer]);
    WorkerTask_Post(first, renderer->scenePasses[1][viewport][buffer]);
    WorkerTask_Post(first, renderer->scenePasses[3][viewport][buffer]);
    for (int pass = 1; pass < 6; ++pass)
        WorkerTask_Post(first, renderer->worldPasses[pass][viewport][buffer]);
}

// 0x8226DF08. Deletes the viewport's tasks in both buffers; the pointers are left as they are.
void WorldRenderer_DeleteViewportTasks(WorldRenderer* renderer, int32_t viewport)
{
    if (!renderer->hasTasks[viewport])
        return;
    for (int buffer = 0; buffer < 2; ++buffer)
    {
        delete renderer->sortPasses[viewport][buffer];
        delete renderer->mapPasses[0][viewport][buffer];
        for (int pass = 0; pass < 6; ++pass)
            delete renderer->worldPasses[pass][viewport][buffer];
        for (int pass = 0; pass < 3; ++pass)
            delete renderer->itemPasses[viewport][pass][buffer];
        delete renderer->mapPasses[1][viewport][buffer];
        delete renderer->mapPasses[2][viewport][buffer];
        delete renderer->mapPasses[4][viewport][buffer];
        delete renderer->mapPasses[3][viewport][buffer];
        for (int pass = 0; pass < 4; ++pass)
            delete renderer->scenePasses[pass][viewport][buffer];
        for (int item = 0; item < 2; ++item)
        {
            delete renderer->syncTasks[0][viewport][item][buffer];
            delete renderer->syncTasks[1][viewport][item][buffer];
            delete renderer->syncTasks[2][viewport][item][buffer];
        }
    }
    renderer->hasTasks[viewport] = 0;
}

// 0x8237A0E8. Waits for both workers, then resets the command buffers of every viewport that has tasks. The Xbox also
// waits for the GPU, but here each buffer waits for its own last run.
void WorldRenderer_ResetCommandBuffers(WorldRenderer* renderer)
{
    for (RendererWorker* worker : renderer->workers)
    {
        EmptyTask fence;
        WorkerTask_Post(worker, &fence);
        WorkerTask_Wait(&fence);
    }
    for (int buffer = 0; buffer < 2; ++buffer)
    {
        for (int viewport = 0; viewport < kViewportCount; ++viewport)
        {
            if (!renderer->hasTasks[viewport])
                continue;
            RenderCommandBuffer_Reset(renderer->mapPasses[0][viewport][buffer]->commands);
            RenderCommandBuffer_Reset(renderer->mapPasses[1][viewport][buffer]->commands);
            RenderCommandBuffer_Reset(renderer->mapPasses[2][viewport][buffer]->commands);
            RenderCommandBuffer_Reset(renderer->mapPasses[4][viewport][buffer]->commands);
            RenderCommandBuffer_Reset(renderer->mapPasses[3][viewport][buffer]->commands);
            for (int pass = 0; pass < 3; ++pass)
                RenderCommandBuffer_Reset(renderer->itemPasses[viewport][pass][buffer]->commands);
            for (int pass = 0; pass < 4; ++pass)
                RenderCommandBuffer_Reset(renderer->scenePasses[pass][viewport][buffer]->commands);
            for (int pass = 0; pass < 6; ++pass)
                RenderCommandBuffer_Reset(renderer->worldPasses[pass][viewport][buffer]->commands);
        }
    }
}

// 0x8237A270. Begins and ends the command buffer empty on the command-buffer device, which resets it.
void RenderCommandBuffer_Reset(RenderCommandBuffer* const* commands)
{
    const uint64_t tags[5] = {};
    D3DDevice* device = g_commandBufferDevice;
    D3DDevice_BeginCommandBuffer(device, *commands, 16, tags, nullptr, 0);
    D3DDevice_EndCommandBuffer(device);
}

// 0x8224CF70. Renders a scene that has its own pass into a rectangle aligned to 32 units, then resolves it into the
// scene's texture.
void UIScene_RenderToTexture(UIScene* scene)
{
    if (scene->transitionState == 5 || !scene->hasOwnRenderPass)
        return;
    UIScene_FitRenderTexture(scene);
    void* context = scene->app->deviceContext;
    Vec4 position;
    XuiElementGetPosition(scene->object, &position);
    const int32_t x = static_cast<int32_t>(position.x);
    const int32_t y = static_cast<int32_t>(position.y);
    const float scale = Layout_PixelsPerUnit();
    const auto toPixels = [scale](int32_t units) { return static_cast<int32_t>(static_cast<float>(units) * scale); };
    const int32_t left = x - (x & 31);
    const int32_t top = y - (y & 31);
    D3DRect rect;
    rect.x1 = toPixels(left);
    rect.y1 = toPixels(top);
    rect.x2 = toPixels(left + scene->renderWidth);
    rect.y2 = toPixels(top + scene->renderHeight);
    Render_SaveTargetsAndClear(&rect);
    XuiRender_Begin(context, 0);
    Matrix44 saved;
    ComObject_CallVf24(context, &saved);
    const Matrix44 view = Matrix44_Scaling(scale, scale, 1.0f);
    ComObject_CallVf23(context, &view);
    XuiMessage message;
    XuiRenderData data;
    XuiMessage_InitDefaultRender(&message, &data, context);
    XuiSendMessage(scene->object, &message);
    ComObject_CallVf23(context, &saved);
    XuiRender_End(context);
    D3DDevice_SetViewportEnabled(g_device, 1);
    Render_ResolveAndRestoreTargets(scene->renderTexture);
}

int32_t g_drawsVolumeClouds = 1; // 0x82D9A3D8

// 0x821EEE28. The viewport's three slices of view items, last first, each under its predication, then the sky models.
void WorldRenderer_DrawViewItemsAndSky(WorldRenderer* renderer, int32_t viewport)
{
    constexpr uint32_t kPredication[3] = {3, 12, 0};
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 32, 96);
    for (int i = 2; i >= 0; --i)
    {
        if (RendererPass* const task = WaitTask(renderer, renderer->itemPasses[viewport][i], viewport))
        {
            D3DDevice_SetPredication(g_device, kPredication[i]);
            RunCommands(task);
        }
    }
    D3DDevice_SetPredication(g_device, 0);
    RunCommands(WaitTask(renderer, renderer->scenePasses[0][viewport], viewport));
}

namespace
{
// Port only: how the graphics options' effects are told what the scene is looked at with.
struct SceneView
{
    float port[4];
    float projection[4];
};

bool SceneViewOf(const WorldRenderer* renderer, int32_t viewport, SceneView* view)
{
    if (renderer->drawnBuffer == kNoBuffer)
        return false;
    const RendererViewFrame& frame = renderer->buffers[renderer->drawnBuffer]->views[viewport];
    const Matrix44& m = frame.projection;
    *view = {{static_cast<float>(frame.viewport.x), static_cast<float>(frame.viewport.y),
              static_cast<float>(frame.viewport.width), static_cast<float>(frame.viewport.height)},
             {}};
    if (!frame.isStarted || view->port[2] <= 0.0f || view->port[3] <= 0.0f || m.r[0].x == 0.0f || m.r[1].y == 0.0f)
        return false;
    const float projection[4] = {m.r[2].z, m.r[3].z, 1.0f / m.r[0].x, 1.0f / m.r[1].y};
    std::copy(std::begin(projection), std::end(projection), view->projection);
    return true;
}

bool HasRays(const WorldRenderer* renderer, uint32_t effects)
{
    return renderer->drawnBuffer != kNoBuffer && RayTracing_IsOn(renderer->buffers[renderer->drawnBuffer], effects);
}

// The rays' depths are of this size too, which what they mirror has to have.
bool RaysAreHalfSize()
{
    return g_graphicsQuality.rayQuality.load() != render::RayQuality::High;
}

// Port only: the graphics options' shade in corners and reflections, over all that's solid and under what's drawn after
// that. The reflections are of those draws whose start D3DDevice_BeginReflections was told of.
void DrawSolidEffects(const WorldRenderer* renderer, int32_t viewport, EffectLevel reflections, bool tracesRays)
{
    constexpr uint32_t kShadeCorners = render::kRaysForCorners | render::kRaysForBounce;
    const EffectLevel occlusion = HasRays(renderer, kShadeCorners) ? EffectLevel::Off : g_graphicsQuality.occlusion.load();
    SceneView view;
    if ((occlusion == EffectLevel::Off && reflections == EffectLevel::Off) || !SceneViewOf(renderer, viewport, &view))
        return;
    const auto pick = [](EffectLevel level, uint32_t low, uint32_t medium, uint32_t high)
    { return level == EffectLevel::Low ? low : level == EffectLevel::Medium ? medium : high; };
    if (occlusion != EffectLevel::Off)
        D3DDevice_DrawOcclusion(g_device, view.port, view.projection, pick(occlusion, 8, 12, 16),
                                occlusion != EffectLevel::High);
    if (reflections != EffectLevel::Off)
        D3DDevice_DrawReflections(g_device, view.port, view.projection, pick(reflections, 24, 48, 64),
                                  tracesRays ? RaysAreHalfSize() : reflections != EffectLevel::High, tracesRays);
}

// Port only: has rays draw what the water mirrors, of the scene as it's so far.
void MirrorSceneInWater(const WorldRenderer* renderer, int32_t viewport)
{
    if (HasRays(renderer, render::kRaysForWater))
        D3DDevice_MirrorInWater(g_device, g_reflectionColourTarget, *g_reflectionTexture,
                                renderer->buffers[renderer->drawnBuffer]->mirrorPoints[viewport].y);
}

// Port only: runs the scene's tasks once for the RTX options, whose rays need all of its depths before it's drawn.
void TraceSceneRays(WorldRenderer* renderer, int32_t viewport)
{
    SceneView view;
    if (!HasRays(renderer, UINT32_MAX) || !SceneViewOf(renderer, viewport, &view))
        return;
    constexpr int32_t kNight = 3; // of "timeofdaysettings"
    const WorldLevel* const level = renderer->world->level;
    D3DDevice_BeginRayDepths(g_device, view.port, view.projection,
                             {RayTracing_Effects(), g_graphicsQuality.rayQuality, g_graphicsQuality.rayView,
                              level && level->timeOfDayIndex == kNight, g_graphicsQuality.sunlight,
                              g_graphicsQuality.skyLight});
    WorldRenderer_DrawViewItemsAndSky(renderer, viewport);
    RunCommands(WaitTask(renderer, renderer->scenePasses[2][viewport], viewport));
    RunCommands(WaitTask(renderer, renderer->worldPasses[2][viewport], viewport));
    RunCommands(WaitTask(renderer, renderer->scenePasses[1][viewport], viewport)); // for what's see-through
    D3DDevice_TraceRays(g_device);
}
} // namespace

// 0x823946F8. Pass 0's scene: the recorded tasks, the first three particle tables, the effects over the scene copy
// and the water; then the scene copies, the render hook and the sceneObjects' RenderScenePass.
void World_DrawEarlyScene(GameWorld* world, int32_t viewport)
{
    const RenderFrameMessage frame = ViewportMessage(world, viewport);
    const ScenePassMessage message{0, static_cast<uint32_t>(viewport), &frame};
    const bool reflectsRays = HasRays(world->renderer, render::kRaysForReflections);
    const EffectLevel chosen = g_graphicsQuality.screenReflections;
    const EffectLevel reflections = reflectsRays && chosen == EffectLevel::Off ? EffectLevel::Medium : chosen;
    TraceSceneRays(world->renderer, viewport);
    if (reflections != EffectLevel::Off)
        D3DDevice_BeginReflections(g_device, false);
    WorldRenderer_DrawViewItemsAndSky(world->renderer, viewport);
    WorldRenderer* renderer = world->renderer;
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 64, 64);
    RunCommands(WaitTask(renderer, renderer->scenePasses[2][viewport], viewport));
    renderer = world->renderer;
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 40, 88);
    RunCommands(WaitTask(renderer, renderer->worldPasses[2][viewport], viewport));
    DrawSolidEffects(renderer, viewport, reflections, reflectsRays);
    for (int i = 0; i < 3; ++i)
        ParticleEmitterTable_Render(world->particles.tables[i], world->particles.world, viewport);
    if (world->effectManager)
        EffectManager_DrawOverSceneCopy(world->effectManager, world->clock.time, viewport);
    if (world->water->bodyCount > 0)
    {
        renderer = world->renderer;
        MirrorSceneInWater(renderer, viewport);
        RendererFrameBuffer* const buffer = renderer->drawnBuffer < 0 ? nullptr : renderer->buffers[renderer->drawnBuffer];
        LevelWater_Render(world->water, viewport, buffer ? &buffer->views[viewport].projection : nullptr);
    }

    D3DRect rect;
    Viewport_GetSplitScreenPixelRect(static_cast<uint32_t>(viewport), &rect, PostProcess_GetViewportDepth());
    // Port only: until Display_ResolveSceneTextures resolves the depth again, just the decals read its words.
    D3DDevice_Resolve(g_device, 0x14 | (world->decalEntries ? 0 : kResolveBriefWords), &rect, PostProcess_GetViewportDepth(),
                      nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
    Viewport_GetSplitScreenPixelRect(static_cast<uint32_t>(viewport), &rect, PostProcess_GetCurrentViewportCopy(viewport));
    D3DDevice_Resolve(g_device, kResolveRare, &rect, PostProcess_GetCurrentViewportCopy(viewport), nullptr, 0, 0, nullptr, 1.0f, 0,
                      nullptr);
    renderer = world->renderer;
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 40, 88);
    WaitTask(renderer, renderer->worldPasses[1][viewport], viewport);

    VolumeClouds& clouds = world->volumeClouds;
    if (clouds.isReady)
        ++clouds.frameCount;
    if (g_scenePassHook)
        g_scenePassHook(world, static_cast<uint32_t>(viewport), 0);
    PassToObjects(world, message);
    if (!g_klungoPongScenes)
        Frontend_Draw(1, false);
}

// 0x82394AD8. The later scene pass: the see-through items, the sceneObjects' RenderScenePass, the last three particle
// tables and the second render hook, then the shadow balls, only with a single camera.
void World_DrawLateScene(GameWorld* world, int32_t viewport)
{
    const RenderFrameMessage frame = ViewportMessage(world, viewport);
    const ScenePassMessage message{0, static_cast<uint32_t>(viewport), &frame};
    WorldRenderer* renderer = world->renderer;
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 32, 96);
    SceneView view;
    const bool hasGlass = HasRays(renderer, render::kRaysForGlass) && SceneViewOf(renderer, viewport, &view);
    if (hasGlass)
        D3DDevice_BeginReflections(g_device, true);
    RunCommands(WaitTask(renderer, renderer->scenePasses[1][viewport], viewport));
    if (hasGlass)
        D3DDevice_DrawReflections(g_device, view.port, view.projection, 0, RaysAreHalfSize(), true);
    PassToObjects(world, message);
    for (int i = 3; i < 6; ++i)
        ParticleEmitterTable_Render(world->particles.tables[i], world->particles.world, viewport);
    if (g_laterScenePassHook)
        g_laterScenePassHook(world, static_cast<uint32_t>(viewport), 0);
    renderer = world->renderer;
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 32, 96);
    if (RendererPass* const task = WaitTask(renderer, renderer->scenePasses[3][viewport], viewport))
    {
        // Port only: rays already find the shade that these shadow balls stand in for.
        const bool isShaded = HasRays(renderer, render::kRaysForCorners | render::kRaysForBounce);
        if (renderer->buffers[renderer->drawnBuffer]->cameraCount == 1 && !isShaded)
            RunCommands(task);
    }
}

// 0x821F3940. Pass 0's world draws, then with one camera the volume clouds' recorded commands for this frame.
void World_DrawScene(GameWorld* world, int32_t viewport)
{
    World_DrawEarlyScene(world, viewport);
    VolumetricDecals_Draw(world, viewport);
    if (world->effectManager)
        EffectManager_DrawSceneParticles(world->effectManager, world->clock.time, viewport);
    World_DrawLateScene(world, viewport);

    int32_t cameras = 0;
    for (Camera* camera : g_viewportCameras)
    {
        if (camera)
            ++cameras;
    }
    const VolumeClouds& clouds = world->volumeClouds;
    if (cameras != 1 || !g_drawsVolumeClouds || world->objectHolder->hidesAmbientEffects || !clouds.isReady)
        return;
    for (int32_t i = 0; i < 3; ++i)
    {
        if (clouds.shadowFrames[i] != clouds.frameCount)
            continue;
        if (const VolumeCloudsCommandBuffer* commands = clouds.commandBuffers[3 + i])
            D3DDevice_RunCommandBuffer(g_device, commands);
        return;
    }
}
