#include <cstring>
#include <vector>

#include "core/array.h"
#include "core/game_callbacks.h"
#include "core/inline_array.h"
#include "core/io/bundle_database.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/recursive_lock.h"
#include "core/thread_context.h"
#include "core/thread_registry.h"
#include "game/asset_bundle.h"
#include "game/audio_main.h"
#include "game/billboards.h"
#include "game/camera.h"
#include "game/cutscene.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/fixed_pool.h"
#include "game/fx_blobs.h"
#include "game/game_hooks.h"
#include "game/game_main.h"
#include "game/game_mode.h"
#include "game/gpu_particles.h"
#include "game/input.h"
#include "game/level_elements.h"
#include "game/level_load.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/model_textures.h"
#include "game/movie.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/path_mesh.h"
#include "game/physics_world.h"
#include "game/render_frame.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/volume_clouds.h"
#include "game/water_setup.h"
#include "game/world_effects.h"
#include "game/world_part_fe8.h"
#include "game/world_step.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "libraries/havok.h"
#include "platform/platform.h"

void (*dword_82E0B5B8)(void* unk);

namespace
{
// Sends the message to each object on the world's 0x7FC list in state 3.
void SendToActiveObjects(GameWorld* world, void* message, bool keepAlive)
{
    for (auto* entry = InlineArray_Begin<WorldObjectEntry>(world->objects);
         entry < InlineArray_End<WorldObjectEntry>(world->objects); ++entry)
    {
        if (keepAlive)
            LoadingScreen_KeepAlive();
        if (entry->object->sceneState == 3)
            entry->object->vf3(message);
    }
}

// Frees the polygon corners of the list's shapes, then empties it.
void ClearShapes(InlineArray* shapes)
{
    for (auto* shape = InlineArray_Begin<LevelShape>(*shapes); shape < InlineArray_End<LevelShape>(*shapes); ++shape)
    {
        if (shape->type == kLevelShapePolygon)
            InlineArray_Free(&shape->polygon);
    }
    shapes->count = 0;
    shapes->end = shapes->data;
}
} // namespace

// 0x8239EDB0. The task goes after the last link reached through previous from the list head.
void Level_Destroy_helper_8239EDB0(GameWorld* world)
{
    if (!world->levelNumber)
        return;
    auto* const task = static_cast<WorldPendingTask*>(Mem_AllocZeroed(sizeof(WorldPendingTask)));
    task->levelNumber = world->levelNumber;
    InlineArray_Init(&task->placements, sizeof(WorldPendingTask_0C), 0, 0);

    WorldPendingTaskLink* link = &g_pendingTasks;
    while (link->previous)
        link = link->previous;
    WorldPendingTaskLink* const next = link->next;
    link->next = task;
    task->previous = link;
    task->next = next;
    if (next)
        next->previous = task;

    WorldMessageSerialise message{};
    WorldMessage_Init(&message, kObjMsgAvatarSerialise);
    message.task = task;
    SendToActiveObjects(world, &message, true);
    if (task->placements.end == task->placements.data)
        World_RunPendingTask(task);
}

// 0x8239F660
void Level_Destroy_helper_8239F660(GameWorld* world)
{
    WorldScripts& block = world->scripts;
    while (block.stackIndex >= 0)
    {
        ScriptStack& entry = block.stacks[block.stackIndex];
        if (entry.scripts)
        {
            Mem_Free(entry.scripts);
            entry.scripts = nullptr;
        }
        if (entry.conditions)
        {
            Mem_Free(entry.conditions);
            entry.conditions = nullptr;
        }
        --block.stackIndex;
    }

    for (ScriptEventLink* link = world->scriptEvents.next; link;)
    {
        ScriptEventLink* const next = link->next;
        if (link->prev)
            link->prev->next = link->next;
        if (link->next)
            link->next->prev = link->prev;
        link->prev = nullptr;
        link->next = nullptr;
        Mem_Free(link);
        link = next;
    }

    g_depthOfFieldRanges[1] = 0.0f;
    g_depthOfFieldRanges[3] = 0.0f;
    g_depthOfFieldRanges[0] = 0.0f;
    g_depthOfFieldRanges[2] = 0.0f;
    g_depthOfFieldRanges[4] = 0.8f;
    g_depthOfFieldFadeEnd = 0.0f;
    g_depthOfFieldFadeStart = 0.0f;
    if (dword_82E0B5B8)
        dword_82E0B5B8(nullptr);
}

// 0x82391510
void Level_Destroy_helper_82391510(GameWorld* world)
{
    world->isTearingDown = 1;
    WorldRenderer_DevicesFromWorkers(world->renderer);
    Hooks_Call(4, reinterpret_cast<intptr_t>(world));
    if (world->physics.isActive)
        World_util(&world->physics, world);
    LoadingScreen_KeepAlive();
    CutscenePlayer_StopAll(world->cutscenePlayer);
    LoadingScreen_KeepAlive();
    CutCamQueue_Clear(world->cutCams);
    LoadingScreen_KeepAlive();
    if ((world->flags & 2) && g_session.hasFirstPlayer)
        Level_Destroy_helper_8239EDB0(world->unk15A8);
    World_DestroyNuttyAcresBackgroundCollision(world);

    WorldMessage sceneEnd{};
    WorldMessage_Init(&sceneEnd, kObjMsgSceneEnd);
    WorldMessages_Post(world, &sceneEnd);
    LoadingScreen_KeepAlive();
    WorldMessage objectsEnd{};
    WorldMessage_Init(&objectsEnd, kObjMsgSceneEnd);
    SendToActiveObjects(world, &objectsEnd, false);
    World_util_8238B010(world->objectHolder, &objectsEnd);
    LoadingScreen_KeepAlive();

    WorldMessageObject removed{};
    WorldMessage_Init(&removed, kObjMsgSceneControllerRemoved);
    for (WorldLink* link = world->sceneObjectsToDestroy.next; link;)
    {
        SceneControlObj* const object = SceneControlObj::FromLink50(link);
        link = link->next;
        removed.object = object;
        Common_util_8220B828(world, &removed);
        WorldMessages_Post(world, &removed);
        Object_DestroyAndFree(object);
    }
    LoadingScreen_KeepAlive();

    WorldMessageRigidBody bodyRemoved{};
    WorldMessage_Init(&bodyRemoved, kObjMsgSceneRigidBodyRemoved);
    Common_util_8220B828(world, &bodyRemoved);
    World_util_8238B010(world->objectHolder, &bodyRemoved);
    ParticleEmitters_FreeParticlesWithBody(&world->particles, nullptr);
    Common_util_821BE050(world, false);
    LoadingScreen_KeepAlive();
    while (WorldLink* const link = world->arrivingObjects.next)
        Object_DestroyAndFree(WorldEntityObject::FromLink(link));
    LoadingScreen_KeepAlive();

    WorldQueries* const queries = world->queries;
    for (int32_t slot = 0; slot < kThreadSlotCount; ++slot)
    {
        WorldQuery& entry = queries->queries[slot];
        queries->world->objectGrid.slotsInUse[slot] = 1;
        entry.ignored.end = entry.ignored.data;
        entry.ignored.count = 0;
        for (WorldQueryResult& result : entry.results)
        {
            result.body = nullptr;
            if (result.hits)
            {
                Mem_Free(result.hits);
                result.hits = nullptr;
            }
        }
        queries->world->objectGrid.slotsInUse[slot] = 0;
    }
    LoadingScreen_KeepAlive();
    Hooks_Call(5, reinterpret_cast<intptr_t>(world));
    LoadingScreen_KeepAlive();

    if (world->objectGrid.cells)
    {
        Mem_Free(world->objectGrid.cells);
        world->objectGrid.cells = nullptr;
    }
    Common_util_822732D8(&world->objectGrid.bucketPool.arena);
    LoadingScreen_KeepAlive();
    g_billboardCount = 0;
    LoadingScreen_KeepAlive();
    SceneStream_Reset(world->music);
    Audio_StopWorkspaceSounds(static_cast<int32_t>(world->audioWorkspace), 0);
    LoadingScreen_KeepAlive();

    ClearShapes(&world->levelShapes.shapes);
    ClearShapes(&world->levelShapes.secondShapes);
    world->levelShapes.allFlags = 0;
    LoadingScreen_KeepAlive();
    if (world->actorGroups.groups.data)
    {
        world->actorGroups.groups.count = 0;
        world->actorGroups.groups.end = world->actorGroups.groups.data;
    }
    LoadingScreen_KeepAlive();
    world->cylinders.cylinders.count = 0;
    world->cylinders.cylinders.end = world->cylinders.cylinders.data;
    LoadingScreen_KeepAlive();
    LoadingScreen_KeepAlive();

    for (SkyModel& entry : world->skyModels->models)
    {
        if (entry.model)
        {
            DelayedRelease_Free(entry.model);
            entry.model = nullptr;
        }
    }
    Hooks_Call(6, reinterpret_cast<intptr_t>(world));
    LoadingScreen_KeepAlive();
    if (g_frontendOnWorldDestroy)
        g_frontendOnWorldDestroy(g_frontendContext);
    LoadingScreen_KeepAlive();
    Level_Destroy_helper_82396178(&world->navigation);
    LoadingScreen_KeepAlive();
    g_framesSinceWorldDestroy = 0;

    if (world == g_worldSlots[0].world)
    {
        if (g_rumbleEffects)
        {
            auto* const end = reinterpret_cast<RumbleEffect*>(g_rumbleEffects->end);
            for (auto* effect = reinterpret_cast<RumbleEffect*>(g_rumbleEffects->begin); effect < end; ++effect)
            {
                if (effect->asset)
                {
                    Asset_Release(effect->asset);
                    effect->asset = nullptr;
                }
            }
            Mem_Free(g_rumbleEffects);
            g_rumbleEffects = nullptr;
        }
        for (RumbleMotors& pad : g_rumbleMotors)
        {
            pad.sentLevels[0] = 0.0f;
            pad.isEnabled = 0;
            pad.sentLevels[1] = 0.0f;
        }
    }
    LoadingScreen_KeepAlive();
    LoadingScreen_KeepAlive();

    LevelElementLists* const elements = world->elementLists;
    if (elements->lowIds)
    {
        Level_util_82364958(elements->lowIds);
        elements->lowIds = nullptr;
    }
    if (elements->highIds)
    {
        Level_util_82364958(elements->highIds);
        elements->highIds = nullptr;
    }
    LoadingScreen_KeepAlive();
    Level_Destroy_helper_8239F660(world);
    LoadingScreen_KeepAlive();
    if (g_gameMode == 2 || g_gameMode == 4)
        Game_SetMode(1);
    LoadingScreen_KeepAlive();
    LoadingScreen_KeepAlive();

    while (CameraEffectLink* const effect = g_cameraEffects.next)
    {
        if (effect->previous)
            effect->previous->next = effect->next;
        if (effect->next)
            effect->next->previous = effect->previous;
        effect->previous = nullptr;
        effect->next = nullptr;
        Mem_Free(effect);
    }
    LoadingScreen_KeepAlive();

    SortedBoxes* const pool = world->environment->lightBoxes->boxes;
    pool->usedCount = 0;
    pool->lowestFreeSlot = 0;
    pool->slotsEnd = 0;
    pool->needsSorting = 1;
    LoadingScreen_KeepAlive();
    g_environmentConstants.lightBoxes = nullptr;
    LoadingScreen_KeepAlive();
    Level_util_82B48D48();
    LoadingScreen_KeepAlive();
    world->isTearingDown = 0;
}

// 0x8238DA10
void Banjobg_util_8238DA10(ScatterPatch* entry)
{
    if (entry->model)
        DelayedRelease_Free(entry->model);
    if (entry->coverageAsset)
        Asset_Release(entry->coverageAsset);
    if (entry->heightAsset)
        Asset_Release(entry->heightAsset);
    if (entry->items)
        Mem_Free(entry->items);
}

namespace
{
template <typename T> void ReleaseAsset(T*& asset)
{
    if (asset)
    {
        Asset_Release(const_cast<void*>(static_cast<const void*>(asset)));
        asset = nullptr;
    }
}

void ReleaseVertexShader(D3DVertexShader*& shader)
{
    if (shader)
        Resource_UnbindVertexShaderAndRelease(&shader);
}

void ReleasePixelShader(D3DPixelShader*& shader)
{
    if (shader)
        Resource_UnbindPixelShaderAndRelease(&shader);
}

template <typename T> void ReleaseResource(T*& resource)
{
    if (resource)
    {
        D3DResource_Release(resource);
        resource = nullptr;
    }
}

template <typename T> void FreeBlock(T*& block)
{
    if (block)
    {
        Mem_Free(block);
        block = nullptr;
    }
}

// Frees the polygon corners of the list's shapes, then the list.
void FreeShapes(InlineArray* shapes)
{
    for (auto* shape = InlineArray_Begin<LevelShape>(*shapes); shape < InlineArray_End<LevelShape>(*shapes); ++shape)
    {
        if (shape->type == kLevelShapePolygon)
            InlineArray_Free(&shape->polygon);
    }
    InlineArray_Free(shapes);
}

// Removes the phantoms and boxes of a world's 0x1168 groups, then frees the group arrays.
void FreeGroups(GameWorld* world)
{
    void* const physics = t_threadContext.world;
    for (auto* group = InlineArray_Begin<EnclosedArea>(world->enclosedAreas);
         group < InlineArray_End<EnclosedArea>(world->enclosedAreas); ++group)
    {
        for (auto* box = InlineArray_Begin<EnclosedAreaBox>(group->boxes);
             box < InlineArray_End<EnclosedAreaBox>(group->boxes); ++box)
        {
            if (physics && box->phantom)
            {
                if (HavokPhantom_World(box->phantom))
                    hkpWorld_RemovePhantom(physics, box->phantom);
                if (box->phantom)
                {
                    hkReferencedObject_removeReference(box->phantom);
                    box->phantom = nullptr;
                }
            }
            for (uint32_t count = box->occupants.count; count; --count)
                InlineArray_Remove(&box->occupants, box->occupants.data);
            InlineArray_Free(&box->occupants);
        }
        InlineArray_Free(&group->members);
        InlineArray_Free(&group->boxes);
    }
    InlineArray_Free(&world->enclosedAreas);
    InlineArray_Free(&world->enclosedAreaSegments);
    InlineArray_Free(&world->enclosedAreaSurfaces);
}

// Destroys each table's emitters, waiting out those still parents of others, then frees the tables.
void FreeEmitterTables(ParticleManager* emitters)
{
    for (ParticleEmitterTable* table : emitters->tables)
    {
        bool busy;
        do
        {
            busy = false;
            for (int32_t i = 0; i < table->count; ++i)
            {
                if (ParticleEmitter* const emitter = table->entries[i])
                {
                    if (emitter->holderCount)
                        busy = true;
                    else
                        ParticleEmitterTable_DestroyAt(table, i);
                }
            }
        } while (busy);
        Mem_Free(table);
    }
}

// Releases the script assets and the scene's movie-skip pad.
void FreeScriptBlock(WorldScriptRequests* block)
{
    for (auto* asset = InlineArray_Begin<void*>(block->startedScripts); asset < InlineArray_End<void*>(block->startedScripts); ++asset)
    {
        Asset_Release(*asset);
        *asset = nullptr;
    }
    InlineArray_Free(&block->startedScripts);
    InlineArray_Free(&block->requests);
    FreeBlock(block->foundObjects);

    GameWorld* const world = block->world;
    if (world->padListCount)
    {
        bool found = false;
        for (WorldPad* pad = World_CurrentPadList(world)->pad; pad && !found; pad = pad->next)
            found = pad == block->movieSkipPad;
        if (found)
            World_DetachPad(world, block->movieSkipPad);
    }
    block->movieSkipPad->destroy(block->movieSkipPad);
}

// Frees the body instance sets and their links.
void FreeBodySets(GameWorld* world)
{
    for (InstancedBodySet* set = world->instancedBodies; set;)
    {
        InstancedBodySet* const next = set->next;
        if (set->textureAsset)
        {
            Asset_Release(set->textureAsset);
            set->textureAsset = nullptr;
            set->texture = nullptr;
        }
        if (set->secondTextureAsset)
        {
            Asset_Release(set->secondTextureAsset);
            set->secondTextureAsset = nullptr;
            set->secondTexture = nullptr;
        }
        std::memset(set->unk18, 0, sizeof(set->unk18));
        set->bodyCount = 0;
        if (set->vertexBuffer)
            D3DResource_Release(set->vertexBuffer);
        set->vertexBuffer = nullptr;
        set->vertices = nullptr;
        for (InstancedBody* link = set->bodies; link;)
        {
            InstancedBody* const after = link->next;
            Mem_Free(link);
            link = after;
        }
        set->bodies = nullptr;
        Mem_Free(set);
        set = next;
    }
}

// Frees the blob instances with their trails, then the blob sets.
void FreeBlobs(FxBlobsManager* manager)
{
    for (FxBlobsManager_04* node = manager->instances; node;)
    {
        FxBlobsManager_04* const next = node->next;
        FxBlobsInstance* const instance = node->instance;
        for (FxBlobsInstance_04* trail = instance->firstTrail; trail;)
        {
            FxBlobsInstance_04* const after = trail->next;
            Mem_Free(trail);
            trail = after;
        }
        instance->firstTrail = nullptr;
        Mem_Free(instance);
        Mem_Free(node);
        node = next;
    }
    manager->instances = nullptr;

    for (FxBlobsManager_00* set = manager->sets; set;)
    {
        FxBlobsManager_00* const next = set->next;
        FxBlobs_Destroy(set->blobSet);
        Mem_Free(set);
        set = next;
    }
    manager->sets = nullptr;
}

// Releases the light probes, or frees the copies made without an asset.
void FreeLightProbes(GameWorld* world)
{
    LightProbes* const probes = world->lightProbes;
    if (!probes)
        return;
    if (probes->asset)
    {
        ReleaseAsset(probes->asset);
    }
    else
    {
        if (probes->probes)
            Mem_Free(const_cast<uint8_t*>(probes->probes));
        if (probes->probeIndices)
            Mem_Free(const_cast<uint16_t*>(probes->probeIndices));
        if (probes->heights)
            Mem_Free(const_cast<uint8_t*>(probes->heights));
    }
    probes->probes = nullptr;
    probes->probeIndices = nullptr;
    probes->heights = nullptr;
    Mem_Free(probes);
    world->lightProbes = nullptr;
}

// Frees the grid's cells under its lock, then takes the lock for good and closes its event.
void FreeGrid(WorldGrid* grid)
{
    {
        ScopedRecursiveLock scope(&grid->lock);
        Level_Destroy_helper_822D86F0(grid);
    }
    RecursiveLock_Enter(&grid->lock, 0, platform::CurrentThreadId() + 1);
    if (platform::Event* const event = grid->lock.event)
    {
        platform::DestroyEvent(event);
        grid->lock.event = nullptr;
    }
    std::vector<void*>().swap(grid->nodeBlocks);
}
} // namespace

// 0x823903A8
void Level_Destroy_helper_823903A8(GameWorld* world)
{
    WorldRenderer_DevicesFromWorkers(world->renderer);
    if (world->isLoading)
        Level_FinishLoad(world->stateAfterLoad, true);
    Common_util_821BE050(world, true);
    while (g_delayedReleases.count)
    {
        DelayedRelease_Free(reinterpret_cast<DelayedRelease*>(g_delayedReleases.data)->object);
        InlineArray_Remove(&g_delayedReleases, g_delayedReleases.data);
    }
    InlineArray_Free(&g_delayedReleases);
    InlineArray_Init(&g_delayedReleases, sizeof(DelayedRelease), 0, 0);

    if (world->renderer)
    {
        WorldRenderer_Destroy(world->renderer);
        Mem_Free(world->renderer);
    }
    world->renderer = nullptr;
    if (world->level)
    {
        g_worldHooks.destroyLevel(world, world->level);
        world->level = nullptr;
    }
    for (WorldPath* entry = world->paths; entry;)
    {
        WorldPath* const next = entry->next;
        if (!entry->groupMask)
            Common_util_822CFFC0(entry);
        entry = next;
    }
    if (world->collisionEffects)
        Asset_Release(const_cast<void*>(world->collisionEffects));
    FreeGroups(world);

    InlineArray_Free(&world->cylinders.cylinders);
    world->cylinders.world = nullptr;
    InlineArray_Free(&world->actorGroups.avoidedEntities);
    InlineArray_Free(&world->actorGroups.groups);
    world->actorGroups.world = nullptr;
    if (WorldEnvironment* const environment = world->environment)
    {
        WorldEnvironment_3B4* const lights = environment->lightBoxes;
        if (lights->boxes)
            Level_Destroy_helper_82219598(lights->boxes);
        Mem_Free(lights);
        Mem_Free(environment);
        world->environment = nullptr;
    }
    FreeBlock(world->depthOfField);
    FreeEmitterTables(&world->particles);
    Level_Destroy_helper_8238E130(&world->physics);
    FreeBlock(world->setup.background);
    FreeBlock(world->setup.queuedObjects);
    FreeBlock(world->elementLists);
    InlineArray_Free(&world->queuedMessages);
    if (MultiplayerPads* const scene = world->multiplayerPads)
    {
        scene->scenePad->destroy(scene->scenePad);
        scene->scenePad = nullptr;
        Mem_Free(scene);
    }

    InlineArray_Free(&world->objects);
    InlineArray_Free(&world->updatedObjects);
    InlineArray_Free(&world->actorArray);
    InlineArray_Free(&world->playerActorArray);
    for (auto& lists : world->shownEntities)
    {
        for (InlineArray& list : lists)
            InlineArray_Free(&list);
    }
    if (WorldQueries* const queries = world->queries)
    {
        for (WorldQuery& entry : queries->queries)
            InlineArray_Free(&entry.ignored);
        Mem_Free(queries);
        world->queries = nullptr;
    }
    FreeBlock(world->screenQuads);

    WorldNavigation& paths = world->navigation;
    InlineArray_Free(&paths.links);
    paths.meshAsset = 0;
    paths.preprocessedMeshAsset = 0;
    ReleaseAsset(paths.contextTable);
    for (const float*& costs : paths.contextCosts)
        ReleaseAsset(costs);
    ReleaseAsset(paths.shapeRadii);
    InlineArray_Free(&paths.findQueries);
    InlineArray_Free(&paths.stepQueries);

    FreeShapes(&world->levelShapes.shapes);
    FreeShapes(&world->levelShapes.secondShapes);
    ReleaseAsset(world->reverbLevels);
    InlineArray_Free(&world->reverb.zones);
    FreeScriptBlock(&world->scriptRequests);
    FreeGrid(&world->textureGrid.grid);
    FreeBlock(world->skyModels);
    InlineArray_Free(&world->targets);
    for (void*& asset : g_heldAssets)
        ReleaseAsset(asset);

    int32_t worlds = 0;
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.world)
            ++worlds;
    }
    if (worlds == 1)
    {
        for (const WorldSlot& slot : g_worldSlots)
        {
            if (slot.world == world)
            {
                CameraSystem_Init();
                break;
            }
        }
    }

    if (world->objectHolder)
    {
        Level_Destroy_helper_8238ACC8(world->objectHolder);
        world->objectHolder = nullptr;
    }
    if (CutscenePlayer* const player = world->cutscenePlayer)
    {
        InlineArray_Free(&player->cutscenes);
        Mem_Free(player);
        world->cutscenePlayer = nullptr;
    }
    if (CutCamQueue* const cutCams = world->cutCams)
    {
        if (cutCams->queue)
        {
            CutCamQueue_Clear(cutCams);
            Mem_Free(cutCams->queue);
            cutCams->queue = nullptr;
        }
        Mem_Free(cutCams);
        world->cutCams = nullptr;
    }
    if (world->drawLists[0])
    {
        Mem_Free(world->drawLists[0]);
        if (world->drawLists[1])
            Mem_Free(world->drawLists[1]);
        world->drawLists[0] = nullptr;
        world->drawLists[1] = nullptr;
    }
    if (LevelWater* const water = world->water)
    {
        Level_Destroy_helper_82385568(water);
        FreeBlock(water->sheets);
        FreeBlock(water->pendingLevels);
        Mem_Free(water);
        world->water = nullptr;
    }
    if (world->movie.movie)
        World_StopMovie(world);
    for (Movie* movie : world->movie.openedMovies)
    {
        if (movie)
            Movie_Destroy(movie);
    }

    if (WorldMusic* const scene = world->music)
    {
        while (scene->musicDepth)
            Common_util_823A0040(scene, scene->musicStack, &scene->musicDepth);
        while (scene->backgroundDepth)
        {
            if (scene->backgroundDepth > 0)
                Common_util_823A0040(scene, scene->backgroundStack, &scene->backgroundDepth);
        }
        Mem_Free(scene);
        world->music = nullptr;
    }
    Audio_DestroyWorkspace(world->audioWorkspace);
    Level_Destroy_helper_82B48D10();
    while (WorldLink* const link = world->audioPaths.next)
    {
        if (link->prev)
            link->prev->next = link->next;
        if (link->next)
            link->next->prev = link->prev;
        link->prev = nullptr;
        link->next = nullptr;
        auto* const path = static_cast<WorldAudioPath*>(link);
        if (path->variableName)
            Mem_Free(const_cast<char*>(path->variableName));
        Mem_Free(path);
    }
    for (WorldParticleBuffer* entry = world->particleBuffers; entry;)
    {
        WorldParticleBuffer* const next = entry->next;
        if (entry->buffer)
            GpuParticleBuffer_Destroy(entry->buffer);
        Mem_Free(entry);
        entry = next;
    }
    world->particleBuffers = nullptr;

    if (world->screenDroplets)
    {
        g_viewportCallbacks[1][0] = RenderCallbackSlot{};
        g_viewportCallbacks[1][1] = RenderCallbackSlot{};
        Level_Destroy_helper_823138C0(world->screenDroplets);
        world->screenDroplets = nullptr;
    }
    for (WorldBlobsNode* entry = world->blobSets; entry;)
    {
        WorldBlobsNode* const next = entry->next;
        if (entry->blobs)
            FxBlobs_Destroy(entry->blobs);
        Mem_Free(entry);
        entry = next;
    }
    world->blobSets = nullptr;
    if (WorldQuadLists* const quads = world->quadLists)
    {
        for (QuadList* list = quads->quadLists; list;)
        {
            QuadList* const next = list->next;
            DecalBatch_Destroy(list);
            list = next;
        }
        quads->quadLists = nullptr;
        Mem_Free(quads);
        world->quadLists = nullptr;
    }
    if (world->fog)
    {
        FxFog_Destroy(world->fog);
        world->fog = nullptr;
    }
    if (world->effectManager)
    {
        Level_Destroy_helper_823176F8(world->effectManager);
        Mem_Free(world->effectManager);
        world->effectManager = nullptr;
    }

    ReleaseVertexShader(world->unkC34);
    ReleasePixelShader(world->unkC38);
    ReleaseVertexShader(world->chameleon.vertexShader);
    ReleasePixelShader(world->chameleon.pixelShader);
    ReleaseAsset(world->chameleon.perturbationTexture);
    ReleaseVertexShader(world->unkC90);
    ReleasePixelShader(world->unkC94);
    ReleasePixelShader(world->unkC98);
    ReleaseResource(world->unkCA0);
    ReleaseResource(world->unkC9C);
    FreeBodySets(world);
    ReleaseVertexShader(world->instancedBodyVertexShader);
    ReleasePixelShader(world->instancedBodyPixelShader);
    ReleaseVertexShader(world->motionBlur.vertexShader);
    ReleasePixelShader(world->motionBlur.pixelShader);
    if (world->motionBlur.lastFrame)
        Resource_UnbindAndRelease(&world->motionBlur.lastFrame);
    VolumeClouds_Shutdown(&world->volumeClouds);
    ReleaseVertexShader(world->rain.streakVertexShader);
    ReleasePixelShader(world->rain.streakPixelShader);
    ReleaseVertexShader(world->rain.compositeVertexShader);
    ReleasePixelShader(world->rain.compositePixelShader);
    ReleaseAsset(world->rain.texture);
    FreeBlobs(&world->blobsManager);
    FreeLightProbes(world);

    ReleaseVertexShader(world->ambientOcclusion.vertexShader);
    for (D3DPixelShader*& shader : world->ambientOcclusion.pixelShaders)
        ReleasePixelShader(shader);
    ReleaseResource(world->ambientOcclusion.colorSurface);
    ReleaseResource(world->ambientOcclusion.secondSurface);
    ReleaseVertexShader(world->decalCullShader);
    for (WorldPartFE8_Entry* entry = world->decalEntries; entry;)
    {
        WorldPartFE8_Entry* const next = entry->next;
        Level_Destroy_helper_82331950(entry);
        entry = next;
    }
    world->decalEntries = nullptr;
    Level_Destroy_helper_82332388(&world->wind);
    ReleaseVertexShader(world->ghostBlocks.vertexShader);
    ReleasePixelShader(world->ghostBlocks.pixelShader);
    ModelMembranes_ReleaseResources();

    if (world->fixedPad)
    {
        World_DetachPad(world, world->fixedPad);
        world->fixedPad->destroy(world->fixedPad);
        world->fixedPad = nullptr;
    }
    Mem_Free(world->padLists);
    world->padLists = nullptr;
    InlineArray_Free(&world->turningParts.parts);
    InlineArray_Free(&world->turningParts.queuedMotions);
    for (auto* entry = InlineArray_Begin<ScatterPatch>(world->scatterPatches);
         entry < InlineArray_End<ScatterPatch>(world->scatterPatches); ++entry)
        Banjobg_util_8238DA10(entry);
    InlineArray_Free(&world->scatterPatches);
    World_PrepareForLoad();

    for (AssetId& id : world->bundles.bundles)
    {
        UsesStr_aid_bundle_banjox_common(&id);
        FileStreamer_WaitForPending(0);
        BundleSlots_Release(&id);
        id = 0;
    }
    world->~GameWorld();
    Mem_Free(world);
}
