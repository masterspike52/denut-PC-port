#include "game/render_frame.h"

#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <new>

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
#include "game/loading_screen.h"
#include "game/particle_render.h"
#include "game/picture_motion.h"
#include "game/post_process.h"
#include "game/profiles.h"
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
#include "platform/platform.h"
#include "render/renderer.h"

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
D3DTexture* dword_82E199E4;
D3DSurface* dword_82E199E8;
D3DSurface* dword_82E199EC;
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
    RenderCache_Init(&renderer->lights);
    renderer->world = world;
    renderer->filledBuffer = -1;
    renderer->holdsDevices = 1;
    renderer->drawnBuffer = -1;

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
        Game_util_8226DF08(renderer, viewport);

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
    RenderCache_Destroy(&renderer->lights);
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
        Game_shared_821F1A78(g_device, *commands);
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
        Game_shared_821F1A78(g_device, *task->commands);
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

// Hands each object on the world's 0x50C list the message through vf9.
void PassToObjects(GameWorld* world, const ScenePassMessage& message)
{
    for (WorldLink* link = world->sceneObjects.next; link; link = link->next)
        SceneListObject::FromLink(link)->vf9(&message);
}

// Runs each viewport's five passes, which the worker tasks recorded last frame.
// Game_util_821EFD38's last two arguments look like a vertex and pixel shader GPR split; they add up to 128.
void RunViewportTasks(WorldRenderer* renderer)
{
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        if (!g_viewportCameras[viewport])
            continue;
        Game_util_821EFD38(g_device, 0, 64, 64);
        RunTask(renderer, 0, viewport);
        Game_util_821EFD38(g_device, 0, 112, 16);
        RunTask(renderer, 1, viewport);
        RunTask(renderer, 2, viewport);
        Game_util_821EFD38(g_device, 0, 88, 40);
        RunTask(renderer, 3, viewport);
        Game_util_821EFD38(g_device, 0, 32, 96);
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
        object->vf8(&message);
    }
}

// Starts next frame's tasks for each viewport that has none running in either buffer.
void StartViewportTasks(WorldRenderer* renderer)
{
    if (renderer->isOverloaded)
    {
        Game_RenderFrame_helper_8237A0E8(renderer);
        Game_shared_82244160(renderer);
    }
    if (renderer->drawnBuffer == kNoBuffer)
        return;
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        if (!ViewportStarted(renderer, renderer->filledBuffer, viewport) &&
            !ViewportStarted(renderer, renderer->drawnBuffer, viewport))
            Game_util_8226DF08(renderer, viewport);
    }
}
} // namespace

// 0x821F1460
void Game_RenderFrame()
{
    if ((LoadingScreen_ShouldPump() && !g_isPreparingWorld) || !g_loadingScreenReady)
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
        Game_RenderFrame_helper_82227550(world);
    Hooks_Call(18, 0);

    if (CurrentWorld())
    {
        WorldRenderer* renderer = world->renderer;
        Game_RenderFrame_helper_821CE958(renderer);
        for (int viewport = 0; viewport < kViewportCount; ++viewport)
        {
            if (g_viewportCameras[viewport])
                Game_RenderFrame_helper_821D4878(renderer, viewport);
        }
        RunViewportTasks(renderer);
        ReleaseHeldAssets();
        RenderWorldObjects(world);
    }

    if (world && world->effectManager)
        Game_RenderFrame_helper_82220A30(world->effectManager, world, world->clock.time);
    Hooks_Call(48, 0);
    if (!g_klungoPongScenes && g_app)
        SceneTable_ForEach(g_app->sceneTable, Game_RenderFrame_callback_823B8128, g_app);
    const bool hasPictures = CurrentWorld() && PictureMotion_BeginPicture(g_device, world->renderer);
    if (hasPictures && !g_backgroundSkipsColourClear)
        uiPass = 63; // or each picture would need the screen from before
    Game_util_82246AF0(uiPass);
    Game_RenderFrame_helper_82283918();
    if (CurrentWorld())
        StartViewportTasks(world->renderer);
    Game_RenderFrame_helper_82284400();
    Game_RenderFrame_helper();
    Display_PresentFrame();
    Render_ResetDeviceState();
    if (hasPictures)
        PictureMotion_WaitForNextUpdate();
}

void Game_PrepareWorld()
{
    constexpr uint32_t kCopyIntervalMs = 60; // of two of the loading screen's frames, which the GPU needs too
    constexpr uint32_t kRetryIntervalMs = 250;
    constexpr uint32_t kLongestExtraMs = 100;
    constexpr uint32_t kCopyTimeMs = 8;
    if (!CurrentWorld() || !g_loadingScreenReady)
        return;

    uint32_t wait = 0;
    while (g_transitionIsLoading)
    {
        // Starting just after one of the loading screen's frames leaves the most time before its next.
        const uint32_t start = platform::TickCount();
        uint32_t waited = 0;
        for (bool isJustAfter = false; (waited < wait || !isJustAfter) && waited < wait + kLongestExtraMs;)
        {
            platform::SleepThread(1);
            const int32_t last = g_lastLoadingPumpTime;
            LoadingScreen_KeepAlive();
            isJustAfter = g_lastLoadingPumpTime != last;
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
        if (!render::TakeDrawsLeftOut() && !areCopiesLeft)
            return;
        wait = areCopiesLeft ? kCopyIntervalMs : kRetryIntervalMs; // pipelines take the other threads a while
    }
}

// 0x823B8128. Draws each scene whose XUI object is still alive, unless the entry's isRemoved is set.
void Game_RenderFrame_callback_823B8128(void* entryData, void*)
{
    const auto* entry = static_cast<const SceneTableEntry*>(entryData);
    if (XuiHandleIsValid(entry->object) && !entry->isRemoved)
        Game_RenderFrame_callback_helper(UIScene_FromObject(entry->object));
}

// 0x821B8920. Steps each updating world's frame counters, from the last slot; the active one also resets per-frame state.
void Game_RenderFrame_helper()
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
void Game_RenderFrame_helper_82283918()
{
    GameWorld* const world = CurrentWorld();
    Matrix44 projections[kViewportCount];
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        if (!Game_shared_8223B520(world, viewport))
            continue;
        dword_82E1B6C8 = 1;
        Viewport_ApplyAspect();
        Restart_Begin();
        Viewport_ApplyAspect();
        Restart_Finish();
        const ViewportView& slot = g_viewportViews[viewport];
        Common_util_82239C18(g_drawContexts[2], slot.isActive ? &slot.projection : &g_projectionMatrix);
        Common_util_82200498(g_drawContexts[2], slot.isActive ? &slot.view : &g_viewMatrix);
        Game_RenderFrame_helper_822416D8(0, viewport);
        Restart_Begin();
        Viewport_ApplyAspect();
        Restart_Finish();
        projections[viewport] = g_projectionMatrix;
    }
    LoadingScreen_util();
    Game_RenderFrame_helper_8224F2F8(world);
    if (g_secondToneSwitch || g_adaptsExposure)
        ToneMapping_Render();
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        if (Game_shared_8223B520(world, viewport))
            Game_RenderFrame_helper_822416D8(1, viewport);
    }
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        if (Game_shared_8223B520(world, viewport))
            Game_RenderFrame_helper_822416D8(2, viewport);
    }
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        if (!Game_shared_8223B520(world, viewport))
            continue;
        Game_RenderFrame_helper_822416D8(3, viewport);
        ViewportView& slot = g_viewportViews[viewport];
        slot.projection = projections[viewport];
        slot.view = g_viewMatrix;
        slot.eye = g_currentCamera ? g_currentCamera->position : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        slot.isActive = 1;
        slot.forward = g_cameraForward;
    }
    Game_RenderFrame_helper_822416D8(4, 0);
    Game_RenderFrame_helper_82208D10();
}

// 0x822416D8
void Game_RenderFrame_helper_822416D8(int32_t pass, int32_t viewport)
{
    constexpr int32_t kLastPassInWorld = 2;
    GameWorld* const world = CurrentWorld();
    if (world)
    {
        const WorldRenderer* const renderer = world->renderer;
        if (pass <= kLastPassInWorld && renderer->drawnBuffer != kNoBuffer)
            PictureMotion_SetView(g_device, renderer->buffers[renderer->drawnBuffer], viewport);
        Game_RenderFrame_helper_822412B8(world, pass, viewport);
        D3DDevice_SetMotion(g_device, nullptr);
    }
    else if (pass == 4 && !g_klungoPongScenes)
        Game_shared_821D6F28(0, 0);
    if (g_afterWorldRenderHook)
        g_afterWorldRenderHook(world);
}

// 0x8223B520
bool Game_shared_8223B520(GameWorld* world, int32_t viewport)
{
    if (!g_isViewportUsed[viewport])
        return false;
    Camera* const camera = g_viewportCameras[viewport];
    return Game_shared_822BC8E8(world, viewport, camera, 0) && Game_shared_82248958(world, viewport, camera);
}

// 0x82208D10. Bars at the sides then at the top and bottom; the Xbox takes the camera's x, not its y, from the bottom
// bar's top.
void Game_RenderFrame_helper_82208D10()
{
    const float aspect = Game_util_82208C50();
    const float target = Game_util_822050D0();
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
WorldDrawEntry* Common_util_8221A110(WorldDrawList* list)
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
void Game_RenderFrame_helper_82227550(GameWorld* world)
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
        entry->object->vf12(perSlot, list);
}

// 0x821CE958. Swaps the buffers and sets up the new one's items for each active viewport.
void Game_RenderFrame_helper_821CE958(WorldRenderer* renderer)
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
    Game_RenderFrame_helper_821CECD0(renderer->buffers[renderer->filledBuffer], renderer->world, &renderer->lights);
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
            Game_RenderFrame_helper_821B95A8(renderer, viewport);
        }
    }
    Game_util_82267458(renderer->targets[renderer->filledBuffer], started);
    if (!renderer->isOverloaded)
        Game_shared_82244160(renderer);
}

// 0x821D4878. Runs the viewport's first worldPasses task from the current buffer.
void Game_RenderFrame_helper_821D4878(WorldRenderer* renderer, int32_t viewport)
{
    Game_util_821EFD38(g_device, 0, 40, 88);
    RunTask(renderer, renderer->worldPasses[0], viewport);
}

// 0x821D4938
void Game_RenderFrame_helper_821D4938(WorldRenderer* renderer, int32_t viewport)
{
    Game_util_821EFD38(g_device, 0, 40, 88);
    RunTask(renderer, renderer->worldPasses[3], viewport);
}

// 0x822533B0
void Game_RenderFrame_helper_822533B0(WorldRenderer* renderer, int32_t viewport)
{
    Game_util_821EFD38(g_device, 0, 40, 88);
    RunTask(renderer, renderer->worldPasses[4], viewport);
}

// 0x82243DE0. Resolves the viewport's frame, then runs its last worldPasses task.
void Game_RenderFrame_helper_82243DE0(GameWorld* world, int32_t viewport)
{
    D3DRect rect;
    Viewport_GetSplitScreenPixelRect(static_cast<uint32_t>(viewport), &rect, Game_util_821FFF38(viewport));
    D3DDevice_Resolve(g_device, 0, &rect, Game_util_821FFF38(viewport), nullptr, 0, 0, nullptr, 1.0f, 0,
                      nullptr);
    WorldRenderer* const renderer = world->renderer;
    Game_util_821EFD38(g_device, 0, 32, 96);
    RunTask(renderer, renderer->worldPasses[5], viewport);
}

// 0x82244160. Posts each worker's next task, the per-viewport work, then each worker's buffer and follow-up tasks.
void Game_shared_82244160(WorldRenderer* renderer)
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
            Game_shared_helper_822313A0(renderer, viewport);
    }
    for (int i = 0; i < 2; ++i)
        WorkerTask_Post(renderer->workers[i], renderer->statsTasks[i][renderer->filledBuffer]);
    for (RendererWorker* worker : renderer->workers)
        WorkerTask_Post(worker, worker->followUpTasks[worker->lastPosted]);
}

// 0x82284400. Draws the overlay texture fitted to its width, centred vertically, tinted by its alpha.
void Game_RenderFrame_helper_82284400()
{
    if (!g_drawsOverlay)
        return;
    Common_util_821EC7E8(g_overlayTexture, 0);
    D3DDevice* device = g_device;
    const uint32_t width = static_cast<uint32_t>(static_cast<int64_t>(g_overlayHigh[0] - g_overlayLow[0]));
    D3DViewport saved;
    saved.x = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[0]));
    saved.y = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[1]));
    saved.width = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[2]));
    saved.height = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[3]));
    saved.minZ = device->viewport[4];
    saved.maxZ = device->viewport[5];

    const int32_t textureWidth = GetU16_24(g_overlayTexture);
    const int32_t textureHeight = GetU16_26(g_overlayTexture);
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
    D3DDevice_SetStateBit31(g_device, 1);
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

// 0x82267458. When the started viewports change, remakes their surfaces and the texture headers placed over
// g_shadowMapTextures; with two viewports the second's sit one surface's EDRAM size further in.
void Game_util_82267458(RendererTargets* targets, const uint8_t* started)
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
            const uint32_t size = count == 1 ? (i == 0 ? 1024 : 768) : 512;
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
            const uintptr_t base = (g_shadowMapTextures[i]->baseAddressWord & 0xFFFFF000u) + stride * viewport;
            XGOffsetResourceAddress(texture, reinterpret_cast<void*>(base));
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
} // namespace

// 0x8237BF58
RendererTargets* RenderTargetsUser_Init(RendererTargets* targets, uint32_t index)
{
    targets->bufferIndex = index;
    D3DSurfaceParameters parameters = {};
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
    if (!g_shadowMapTextures[0])
        g_shadowMapTextures[0] = CreatePlainTexture(1024, 1024, kTargetShadowFormat);
    if (!g_shadowMapTextures[1])
    {
        g_shadowMapTextures[1] = static_cast<D3DTexture*>(Mem_Alloc(sizeof(D3DTexture)));
        D3DTexture header;
        std::memcpy(g_shadowMapTextures[1], PostProcess_LargeBufferTexture(&header, 1024, 1024, kTargetShadowFormat, 0, nullptr),
                    sizeof(D3DTexture));
    }
    if (!g_shadowTileTarget)
        g_shadowTileTarget = D3DDevice_CreateSurface(512, 512, kTargetShadowFormat, 0, &parameters);
    if (!g_farShadowMap)
        g_farShadowMap = CreatePlainTexture(2048, 2048, 0x2DA2AB5E);
    if (!g_shadowTileTexture)
    {
        g_shadowTileTexture = static_cast<D3DTexture*>(Mem_Alloc(sizeof(D3DTexture)));
        XGSetTextureHeaderEx(512, 512, 1, 0x200, kTargetShadowFormat, 0, 0, 0, 0, 0, g_shadowTileTexture, nullptr, nullptr);
        XGOffsetResourceAddress(g_shadowTileTexture, reinterpret_cast<void*>(
                                                    static_cast<uintptr_t>(g_shadowMapTextures[0]->baseAddressWord & 0xFFFFF000u)));
    }
    if (!g_shadowTileCopyTarget)
        g_shadowTileCopyTarget = D3DDevice_CreateSurface(512, 512, 0x2D22AB9F, 0, &parameters);
    if (!g_rotationNoiseTexture)
    {
        g_rotationNoiseTexture = CreatePlainTexture(32, 32, 0x2D200199);
        RotationNoise_Fill();
    }
    if (!g_reflectionColourTarget)
        g_reflectionColourTarget = D3DDevice_CreateSurface(320, 180, kTargetColourFormat, 2, &parameters);
    if (!g_reflectionDepthTarget)
    {
        parameters.base += EdramTiles(320, 180, kTargetColourFormat, 2);
        g_reflectionDepthTarget = D3DDevice_CreateSurface(320, 180, 0x1A220197, 2, &parameters);
    }
    if (!g_reflectionTexture)
        g_reflectionTexture = CreatePlainTexture(320, 180, kTargetColourFormat);
    if (!dword_82E199E4)
        dword_82E199E4 = CreatePlainTexture(64, 64, kTargetColourFormat);
    if (!dword_82E199E8)
        dword_82E199E8 = D3DDevice_CreateSurface(256, 256, kTargetColourFormat, 0, nullptr);
    if (!dword_82E199EC)
        dword_82E199EC = D3DDevice_CreateSurface(256, 256, kTargetShadowFormat, 0, nullptr);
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
    Game_util_82267458(targets, started);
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
    if (g_shadowMapTextures[0])
    {
        D3DResource_Release(g_shadowMapTextures[0]);
        g_shadowMapTextures[0] = nullptr;
    }
    FreeHeader(g_shadowMapTextures[1]);
    ReleaseSurface(g_shadowTileTarget);
    if (g_farShadowMap)
        Resource_UnbindAndRelease(&g_farShadowMap);
    FreeHeader(g_shadowTileTexture);
    ReleaseSurface(g_shadowTileCopyTarget);
    if (g_rotationNoiseTexture)
        Resource_UnbindAndRelease(&g_rotationNoiseTexture);
    ReleaseSurface(g_reflectionColourTarget);
    ReleaseSurface(g_reflectionDepthTarget);
    if (g_reflectionTexture)
        Resource_UnbindAndRelease(&g_reflectionTexture);
    if (dword_82E199E4)
        Resource_UnbindAndRelease(&dword_82E199E4);
    ReleaseSurface(dword_82E199E8);
    ReleaseSurface(dword_82E199EC);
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
    World_util_8263E420(texture, 0, 0, 0x1000, &data, &pitch, &layout[0], &layout[1]);
    TextureResource_util_827E51C8(data, pitch / desc.bytesPerBlock, desc.heightInBlocks, nullptr, noise, 128, &rect,
                                  desc.bytesPerBlock);
    D3DResource_Unlock(texture, texture->baseAddressWord & 0xFFFFF000u, texture->mipAddressWord & 0xFFFFF000u);
    Mem_Free(noise);
}

// 0x822313A0. Posts the viewport's tasks for the buffer being filled, in the order the workers run them.
void Game_shared_helper_822313A0(WorldRenderer* renderer, int32_t viewport)
{
    const int32_t buffer = renderer->filledBuffer;
    RendererWorker* const first = renderer->workers[0];
    RendererWorker* const second = renderer->workers[1];
    for (int item = 0; item < 2; ++item)
    {
        WorkerTask_Post(renderer->workers[item], renderer->syncTasks[2][viewport][item][buffer]);
        WorkerTask_Post(renderer->workers[item], renderer->syncTasks[1][viewport][item][buffer]);
    }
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
void Game_util_8226DF08(WorldRenderer* renderer, int32_t viewport)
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

// 0x8237A0E8. Waits for the GPU and both workers, then resets the command buffers of every viewport that has tasks.
void Game_RenderFrame_helper_8237A0E8(WorldRenderer* renderer)
{
    D3DDevice_BlockUntilIdle(g_device);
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
            Game_RenderFrame_helper_8237A270(renderer->mapPasses[0][viewport][buffer]->commands);
            Game_RenderFrame_helper_8237A270(renderer->mapPasses[1][viewport][buffer]->commands);
            Game_RenderFrame_helper_8237A270(renderer->mapPasses[2][viewport][buffer]->commands);
            Game_RenderFrame_helper_8237A270(renderer->mapPasses[4][viewport][buffer]->commands);
            Game_RenderFrame_helper_8237A270(renderer->mapPasses[3][viewport][buffer]->commands);
            for (int pass = 0; pass < 3; ++pass)
                Game_RenderFrame_helper_8237A270(renderer->itemPasses[viewport][pass][buffer]->commands);
            for (int pass = 0; pass < 4; ++pass)
                Game_RenderFrame_helper_8237A270(renderer->scenePasses[pass][viewport][buffer]->commands);
            for (int pass = 0; pass < 6; ++pass)
                Game_RenderFrame_helper_8237A270(renderer->worldPasses[pass][viewport][buffer]->commands);
        }
    }
}

// 0x8237A270. Begins and ends the command buffer empty on the command-buffer device, which resets it.
void Game_RenderFrame_helper_8237A270(RenderCommandBuffer* const* commands)
{
    const uint64_t tags[5] = {};
    D3DDevice* device = g_commandBufferDevice;
    Game_util_82640818(device, *commands, 16, tags, nullptr, 0);
    Game_util_82640DE8(device);
}

// 0x8224CF70. Renders a scene that has its own pass into a 32-aligned rectangle, then resolves it into the scene's texture.
void Game_RenderFrame_callback_helper(UIScene* scene)
{
    if (scene->transitionState == 5 || !scene->hasOwnRenderPass)
        return;
    void* context = scene->app->deviceContext;
    Vec4 position;
    XuiElementGetPosition(scene->object, &position);
    const int32_t x = static_cast<int32_t>(position.x);
    const int32_t y = static_cast<int32_t>(position.y);
    D3DRect rect;
    rect.x1 = x - (x & 31);
    rect.y1 = y - (y & 31);
    rect.x2 = rect.x1 + scene->renderWidth;
    rect.y2 = rect.y1 + scene->renderHeight;
    Render_SaveTargetsAndClear(&rect);
    Game_util_821CB380(context, 0);
    XuiMessage message;
    XuiRenderData data;
    Game_util_823B2BA0(&message, &data, context);
    XuiSendMessage(scene->object, &message);
    CXuiModule_util(context);
    Game_util_821D53E8(g_device, 1);
    Render_ResolveAndRestoreTargets(scene->renderTexture);
}

int32_t g_drawsVolumeClouds = 1; // 0x82D9A3D8

// 0x821EEE28. The viewport's three shadow tasks, last first, each under its predication, then pass 0's opaque task.
void Game_RenderFrame_helper_821EEE28(WorldRenderer* renderer, int32_t viewport)
{
    constexpr uint32_t kPredication[3] = {3, 12, 0};
    Game_util_821EFD38(g_device, 0, 32, 96);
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

// 0x823946F8. Pass 0's scene: the recorded tasks, the first three particle tables, the effects over the scene copy
// and the water; then the scene copies, the render hook and the 0x50C list's vf9.
void Game_RenderFrame_helper_823946F8(GameWorld* world, int32_t viewport)
{
    const RenderFrameMessage frame = ViewportMessage(world, viewport);
    const ScenePassMessage message{0, static_cast<uint32_t>(viewport), &frame};
    Game_RenderFrame_helper_821EEE28(world->renderer, viewport);
    WorldRenderer* renderer = world->renderer;
    Game_util_821EFD38(g_device, 0, 64, 64);
    RunCommands(WaitTask(renderer, renderer->scenePasses[2][viewport], viewport));
    renderer = world->renderer;
    Game_util_821EFD38(g_device, 0, 40, 88);
    RunCommands(WaitTask(renderer, renderer->worldPasses[2][viewport], viewport));
    for (int i = 0; i < 3; ++i)
        Game_shared_82248010(world->particles.tables[i], world->particles.world, viewport);
    if (world->effectManager)
        Game_RenderFrame_helper_8223C178(world->effectManager, world->clock.time, viewport);
    if (world->water->bodyCount > 0)
    {
        renderer = world->renderer;
        RendererFrameBuffer* const buffer = renderer->drawnBuffer < 0 ? nullptr : renderer->buffers[renderer->drawnBuffer];
        Game_RenderFrame_helper_8223B818(world->water, viewport, buffer ? &buffer->views[viewport].projection : nullptr);
    }

    D3DRect rect;
    Viewport_GetSplitScreenPixelRect(static_cast<uint32_t>(viewport), &rect, Common_util_82208B50());
    D3DDevice_Resolve(g_device, 0x14, &rect, Common_util_82208B50(), nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
    Viewport_GetSplitScreenPixelRect(static_cast<uint32_t>(viewport), &rect, Game_util_821FFF38(viewport));
    D3DDevice_Resolve(g_device, 0, &rect, Game_util_821FFF38(viewport), nullptr, 0, 0, nullptr, 1.0f, 0,
                      nullptr);
    renderer = world->renderer;
    Game_util_821EFD38(g_device, 0, 40, 88);
    WaitTask(renderer, renderer->worldPasses[1][viewport], viewport);

    VolumeClouds& clouds = world->volumeClouds;
    if (clouds.isReady)
        ++clouds.frameCount;
    if (g_scenePassHook)
        g_scenePassHook(world, static_cast<uint32_t>(viewport), 0);
    PassToObjects(world, message);
    if (!g_klungoPongScenes)
        Game_shared_821D6F28(1, false);
}

// 0x82394AD8. The later scene pass: pass 1's opaque task, the 0x50C list's vf9, the last three particle tables and
// the second render hook, then pass 3's task, whose commands run only with a single camera.
void Game_RenderFrame_helper_82394AD8(GameWorld* world, int32_t viewport)
{
    const RenderFrameMessage frame = ViewportMessage(world, viewport);
    const ScenePassMessage message{0, static_cast<uint32_t>(viewport), &frame};
    WorldRenderer* renderer = world->renderer;
    Game_util_821EFD38(g_device, 0, 32, 96);
    RunCommands(WaitTask(renderer, renderer->scenePasses[1][viewport], viewport));
    PassToObjects(world, message);
    for (int i = 3; i < 6; ++i)
        Game_shared_82248010(world->particles.tables[i], world->particles.world, viewport);
    if (g_laterScenePassHook)
        g_laterScenePassHook(world, static_cast<uint32_t>(viewport), 0);
    renderer = world->renderer;
    Game_util_821EFD38(g_device, 0, 32, 96);
    if (RendererPass* const task = WaitTask(renderer, renderer->scenePasses[3][viewport], viewport))
    {
        if (renderer->buffers[renderer->drawnBuffer]->cameraCount == 1)
            RunCommands(task);
    }
}

// 0x821F3940. Pass 0's world draws, then with one camera the volume clouds' recorded commands for this frame.
void Game_RenderFrame_helper_821F3940(GameWorld* world, int32_t viewport)
{
    Game_RenderFrame_helper_823946F8(world, viewport);
    Game_RenderFrame_helper_821FD6E0(world, viewport);
    if (world->effectManager)
        Game_RenderFrame_helper_821D4E48(world->effectManager, world->clock.time, viewport);
    Game_RenderFrame_helper_82394AD8(world, viewport);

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
        if (const VolumeClouds_C0* commands = clouds.commandBuffers[3 + i])
            Game_shared_821F1A78(g_device, commands);
        return;
    }
}
