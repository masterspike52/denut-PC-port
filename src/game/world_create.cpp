#include <algorithm>
#include <cstring>
#include <new>

#include "core/array.h"
#include "core/block_pool.h"
#include "core/game_callbacks.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/memory.h"
#include "core/thread_registry.h"
#include "game/audio_main.h"
#include "game/camera.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/game_hooks.h"
#include "game/input.h"
#include "game/level_elements.h"
#include "game/level_load.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/object_grid.h"
#include "game/path_mesh.h"
#include "game/physics_world.h"
#include "game/plankton.h"
#include "game/render_frame.h"
#include "game/tone_mapping.h"
#include "game/world_groups.h"
#include "game/world_part_fe8.h"
#include "game/world_step.h"
#include "game/worlds.h"

namespace
{
// unk_8210715C: the emitter count of each of the world's six particle emitter tables.
constexpr int32_t kEmitterTableSizes[kParticleEmitterTables] = {20, 5, 5, 30, 10, 5};

// The level asset, or 3 when there is none; the Xbox prints that the scene asset isn't set.
uint32_t SceneAssetOrDefault(const GameWorld* world)
{
    return world->assetId ? world->assetId : 3;
}

// A table with room for count emitters and as many distances after its header.
ParticleEmitterTable* NewEmitterTable(int32_t count)
{
    const auto n = static_cast<uint32_t>(count);
    const uint32_t size = static_cast<uint32_t>(sizeof(ParticleEmitterTable)) +
                          n * static_cast<uint32_t>(sizeof(ParticleEmitter*) + sizeof(ParticleEmitterDistance));
    auto* const table = static_cast<ParticleEmitterTable*>(Mem_AllocZeroed(size));
    table->count = count;
    table->entries = reinterpret_cast<ParticleEmitter**>(table + 1);
    table->distances = reinterpret_cast<ParticleEmitterDistance*>(table->entries + n);
    return table;
}

// The same tone mapping state ToneMapping_Init ends with.
void ResetToneMapping()
{
    g_targetLuminance = 0.386f;
    g_adaptsExposure = 0;
    g_neutralExposure = 1.0f;
    g_marksGlow = 0;
    g_exposureStrength = 1.0f;
    g_usesToneShares = 0;
    g_luminanceAdaptRate = 0.1f;
    g_luminancePower = 1.0f;
    g_glowAmount = 1.0f;
    g_glowThreshold = 1.0f;
    for (float& value : g_toneShares)
        value = 0.5f;
    g_adaptedLuminance = 1.0f;
    g_toneTargetIndex = 0;
}

void InitWater(GameWorld* world)
{
    auto* const water = static_cast<LevelWater*>(Mem_AllocZeroed(sizeof(LevelWater)));
    water->simSizeShift = 8;
    water->simShare = 0.015f;
    water->skipsBodies = 1;
    water->vectorDiffusion = 0.9f;
    water->world = world;
    water->scalarDiffusion = 0.4f;
    water->playerPush = 1.0f;
    water->diffusionPasses = 4;
    water->pushReach = 0.5f;
    water->evictionStrength = 15.0f;
    water->evictionDensity = 1.0f;
    water->normalFlatness = 0.5f;
    water->simHoldTime = 2.0f;
    water->simFadeTime = 2.0f;
    water->densityDrift = 0.02f;
    water->sheets = Array_Create(static_cast<uint16_t>(sizeof(LevelWaterSheet)), 1);
    water->pendingLevels = Array_Create(0x1C, 1);
    world->water = water;
}

void InitEffects(GameWorld* world)
{
    void* const memory = Mem_Alloc(sizeof(EffectManager));
    if (!memory)
    {
        world->effectManager = nullptr;
        return;
    }
    auto* const manager = new (memory) EffectManager{};
    manager->world = world;
    manager->nextEffectId = 1;
    manager->lastCleanupTime = world->clock.time;
    constexpr size_t kPlanktonSystem = 19; // 0x78 on the Xbox
    manager->systems[kPlanktonSystem] = new Plankton(manager);
    world->effectManager = manager;
}

void InitLightProbes(GameWorld* world)
{
    auto* const light =
        static_cast<LightProbes*>(Mem_AllocAligned(sizeof(LightProbes), 16));
    std::memset(light, 0, sizeof(LightProbes));
    light->world = world;
    LightProbesParams& params = light->settings;
    for (uint8_t& value : params.unk14)
        value = 100;
    for (uint8_t& value : params.unk18)
        value = 100;
    params.unk08 = 0.32f;
    params.unk10 = 0.7f;
    params.unk1C = 0.24f;
    params.unk20 = 0.24f;
    params.unk30 = 1.0f;
    params.unk24 = 1.0f;
    params.unk28 = 1.0f;
    params.unk2C = 0.7f;
    world->lightProbes = light;
}
} // namespace

// 0x8238F8D8. The block comes zeroed, so the Xbox's stores of zero are left out; it reads two vector registers
// nothing set for baseGravity and gravity, which stay zero here.
GameWorld* World_Create(const AssetId* id, int32_t state)
{
    auto* const world = new (Mem_AllocZeroed(sizeof(GameWorld))) GameWorld;
    world->assetId = *id;
    world->stateAfterLoad = state;
    WorldSurfaces_Init(&world->physics);
    world->holds.world = world;
    world->messageWorld = world;
    world->unk538 = world;
    world->gravityScale = 1.0f;
    world->gravityWorld = world;
    world->gravityChanged = 1;
    WorldGrid& grid = world->textureGrid.grid;
    grid.wantedCellSizeX = 20;
    grid.wantedCellSizeY = 4000;
    grid.wantedCellSizeZ = 20;

    world->objectHolder = WorldMaterials_Create(world);
    InlineArray_Init(&world->enclosedAreas, sizeof(EnclosedArea), 0, 0);
    InlineArray_Init(&world->enclosedAreaSurfaces, sizeof(EnclosedAreaSurface), 0, 0);
    InlineArray_Init(&world->enclosedAreaSegments, sizeof(EnclosedAreaSegment), 3, 0);
    world->bounds.world = world;
    world->actorGroups.world = world;
    InlineArray_Init(&world->actorGroups.groups, sizeof(WorldActorGroup), 4, 0);
    InlineArray_Init(&world->actorGroups.avoidedEntities, sizeof(Entity*), 4, 0);
    world->cylinders.world = world;
    InlineArray_Init(&world->cylinders.cylinders, sizeof(LevelElementCylinderVolumeEntry), 6, 0);
    world->tearDownWorld = world;

    auto* const environment = static_cast<WorldEnvironment*>(Mem_AllocZeroed(sizeof(WorldEnvironment)));
    auto* const lights = static_cast<WorldEnvironmentLightBoxes*>(Mem_Alloc(sizeof(WorldEnvironmentLightBoxes)));
    lights->environment = environment;
    void* const pool = Mem_Alloc(sizeof(SortedBoxes));
    lights->boxes = pool ? ParticlePool_Init(static_cast<SortedBoxes*>(pool)) : nullptr;
    lights->pairCount = 0;
    lights->pairs = 0;
    environment->lightBoxes = lights;
    WorldEnvironment_InitLights(environment);
    environment->world = world;
    world->environment = environment;

    auto* const effect = static_cast<WorldDepthOfField*>(Mem_AllocZeroed(sizeof(WorldDepthOfField)));
    if (!effect->keepsValues)
    {
        effect->ranges[1] = 800.0f;
        effect->ranges[2] = 1.0f;
        effect->ranges[0] = 0.5f;
        effect->ranges[3] = 400.0f; // flt_82DA32D0
        effect->ranges[4] = 0.8f;
    }
    world->depthOfField = effect;

    auto* const background = static_cast<WorldBackground*>(Mem_AllocZeroed(sizeof(WorldBackground)));
    background->world = world;
    world->setup.background = background;
    world->setup.queuedObjects =
        static_cast<QueuedObjectParams*>(Mem_AllocZeroed(sizeof(QueuedObjectParams)));
    auto* const elements = static_cast<LevelElementLists*>(Mem_AllocZeroed(sizeof(LevelElementLists)));
    elements->world = world;
    world->elementLists = elements;
    InlineArray_Init(&world->queuedMessages, sizeof(QueuedWorldMessage), 1, 0);
    auto* const scenePad = static_cast<MultiplayerPads*>(Mem_Alloc(sizeof(MultiplayerPads)));
    world->multiplayerPads = scenePad;
    scenePad->addedCount = 0;
    WorldPad_CreateScene(&scenePad->scenePad);
    world->objectsWorld = world;
    InlineArray_Init(&world->objects, sizeof(WorldObjectEntry), 128, 0);
    InlineArray_Init(&world->updatedObjects, sizeof(WorldEntityObject*), 128, 0);
    InlineArray_Init(&world->actorArray, sizeof(WorldActorEntry), 64, 0);
    InlineArray_Init(&world->playerActorArray, sizeof(WorldPlayerActor), 8, 0);
    for (auto& lists : world->shownEntities)
    {
        for (InlineArray& list : lists)
            InlineArray_Init(&list, sizeof(ShownEntityEntry), 128, 0);
    }

    world->screenQuads = static_cast<QueuedQuads*>(Mem_AllocZeroed(sizeof(QueuedQuads)));
    world->shadowDistanceHigh = 10.0f;
    world->shadowDistanceLow = 1.0f;
    world->shadowScaleLow = 2.5f;
    world->shadowScaleHigh = 8.0f;
    world->shadowBiases[0] = 0.00001f;
    world->shadowBiases[1] = 0.0002f;
    world->shadowBiases[2] = 0.001f;
    auto* const queries = static_cast<WorldQueries*>(Mem_AllocZeroed(sizeof(WorldQueries)));
    queries->world = world;
    for (int32_t slot = 0; slot < kThreadSlotCount; ++slot)
    {
        WorldQuery& query = queries->queries[slot];
        query.world = world;
        query.slot = static_cast<uint32_t>(slot);
        InlineArray_Init(&query.ignored, sizeof(void*), 16, 0);
    }
    world->queries = queries;
    world->objectGrid.world = world;

    WorldContexts_Init(&world->navigation, world);
    world->currentNavigation = &world->navigation;
    world->navigationWorld = world;
    world->levelShapes.world = world;
    InlineArray_Init(&world->levelShapes.shapes, sizeof(LevelShape), 6, 0);
    InlineArray_Init(&world->levelShapes.secondShapes, sizeof(LevelShape), 6, 0);
    world->scriptRequests.world = world;
    InlineArray_Init(&world->scriptRequests.startedScripts, sizeof(void*), 8, 0);
    InlineArray_Init(&world->scriptRequests.requests, sizeof(WorldScriptRequest), 0, 0);
    WorldPad_CreateMerged(&world->scriptRequests.movieSkipPad);
    world->scriptRequests.waitedDialogId = -1;
    auto* const af0 = static_cast<SkyModels*>(Mem_AllocZeroed(sizeof(SkyModels)));
    af0->world = world;
    world->skyModels = af0;
    InlineArray_Init(&world->targets, sizeof(WorldTargetEntry), 32, 0);

    world->clock.world = world;
    world->clock.timeScale = 1.0f;
    world->particles.world = world;
    for (int32_t i = 0; i < kParticleEmitterTables; ++i)
        world->particles.tables[i] = NewEmitterTable(kEmitterTableSizes[i]);
    world->particles.lastEmitterIndex = -1;

    auto* const cutscenes = static_cast<CutscenePlayer*>(Mem_AllocZeroed(sizeof(CutscenePlayer)));
    cutscenes->world = world;
    InlineArray_Init(&cutscenes->cutscenes, sizeof(QueuedCutscene), 0, 0);
    Camera_Init(&cutscenes->camera, "cutscene", 0);
    world->cutscenePlayer = cutscenes;
    auto* const cutCams = static_cast<CutCamQueue*>(Mem_AllocZeroed(sizeof(CutCamQueue)));
    cutCams->queue = RingQueue_Create(static_cast<uint16_t>(std::max<size_t>(sizeof(CutCam), 256)), 2);
    cutCams->owner = world;
    world->cutCams = cutCams;

    world->audioWorkspace = SceneAssetOrDefault(world);
    SceneSfx_LoadBank(world->audioWorkspace);
    auto* const stream = static_cast<WorldMusic*>(Mem_AllocZeroed(sizeof(WorldMusic)));
    stream->workspace = SceneAssetOrDefault(world);
    SceneStream_Reset(stream);
    world->music = stream;

    void* const renderer = Mem_Alloc(sizeof(WorldRenderer));
    world->renderer = renderer ? WorldRenderer_Init(static_cast<WorldRenderer*>(renderer), world) : nullptr;
    for (WorldDrawList*& list : world->drawLists)
    {
        list = static_cast<WorldDrawList*>(Mem_AllocAligned(sizeof(WorldDrawList), 16));
        list->matrixCount = 0;
        list->entryCount = 0;
    }
    world->texturePoolSize = 0x100000;
    world->texturePoolBlockCount = 1;
    InitWater(world);
    world->screenDroplets = ScreenDroplets_Create();
    InitEffects(world);
    ResetToneMapping();

    WorldRain_Init(&world->rain);
    ChameleonEffect_Init(&world->chameleon);
    AssetId damage = 0;
    if (NamedAssets_Find("damageTable", &damage))
        world->collisionEffects = Asset_Get(&damage, 0);
    WorldAmbientOcclusion_Init(&world->ambientOcclusion);
    VolumetricDecals_Init(world);
    WorldWind_Init(world, &world->wind);
    FxGhostBlocks_Init(&world->ghostBlocks);
    ModelMembranes_InitResources();
    world->turningParts.world = world;
    InlineArray_Init(&world->turningParts.parts, sizeof(TurningPart), 5, 0);
    InlineArray_Init(&world->turningParts.queuedMotions, sizeof(QueuedPartMotion), 5, 0);
    world->scatterWorld = world;
    world->unk1094 = 1;
    InlineArray_Init(&world->scatterPatches, sizeof(ScatterPatch), 0, 0);
    world->reverb.world = world;
    world->reverb.zoneReverb = 1;
    world->reverb.defaultReverb = 1;
    InlineArray_Init(&world->reverb.zones, sizeof(ReverbZoneEntry), 0, 0);
    world->pendingTaskWorld = world;

    if (g_returnsToFrontend)
    {
        while (g_pendingTasks.next)
            WorldPendingTask_Destroy(static_cast<WorldPendingTask*>(g_pendingTasks.next));
        g_returnsToFrontend = 0;
    }
    world->padLists = Array_Create(static_cast<uint16_t>(sizeof(WorldPadList)), 4);
    WorldPad_CreateScene(&world->fixedPad);
    World_AttachPad(world, world->fixedPad, "Scene Fixed Pad", 0, 0);
    InitLightProbes(world);
    world->releasesBundles = 1;
    if (g_worldHooks.createLevel)
        world->level = g_worldHooks.createLevel(world);
    Hooks_Call(57, reinterpret_cast<intptr_t>(world));
    return world;
}
