#include "game/worlds.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <mutex>
#include <new>
#include <vector>

#include "assets/content.h"
#include "core/array.h"
#include "core/asset_id.h"
#include "core/string_util.h"
#include "core/asset_id_list.h"
#include "core/asset_key.h"
#include "core/async_load.h"
#include "core/bit_stream.h"
#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/game_callbacks.h"
#include "core/inline_array.h"
#include "core/io/bundle_database.h"
#include "core/io/file_manager.h"
#include "core/io/file_streamer.h"
#include "core/io/io_queue.h"
#include "core/memory.h"
#include "core/thread_context.h"
#include "core/texture_pools.h"
#include "core/thread_registry.h"
#include "core/vector_constants.h"
#include "game/app.h"
#include "game/asset_bundle.h"
#include "game/audio.h"
#include "game/audio_main.h"
#include "game/camera.h"
#include "game/challenges.h"
#include "game/collision_info.h"
#include "game/dialog_camera.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/engine.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_sight.h"
#include "game/entity_states.h"
#include "game/frontend.h"
#include "game/game_hooks.h"
#include "game/global_shaders.h"
#include "game/gpu_particles.h"
#include "game/graphics_quality.h"
#include "game/fixed_pool.h"
#include "game/game_mode.h"
#include "game/garage_block_sets.h"
#include "game/hud_indicators.h"
#include "game/level_script.h"
#include "game/info_point_display.h"
#include "game/ingame_view.h"
#include "game/input.h"
#include "game/intro_movie.h"
#include "game/intro_movie_display.h"
#include "game/level_elements.h"
#include "game/level_load.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/transitions.h"
#include "game/model_textures.h"
#include "game/movie.h"
#include "game/mp_level_game.h"
#include "game/mp_menu_stack.h"
#include "game/mp_objectives.h"
#include "game/mp_results.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/net_game_fields.h"
#include "game/objects.h"
#include "game/path_mesh.h"
#include "game/photo_mode.h"
#include "game/physics_world.h"
#include "game/player_camera.h"
#include "game/post_process.h"
#include "game/profiles.h"
#include "game/r1_audio.h"
#include "game/r1_audio_sources.h"
#include "game/render_frame.h"
#include "game/replay_controls.h"
#include "game/replay_events.h"
#include "game/replay_playback.h"
#include "game/replay_recorder.h"
#include "game/achievements.h"
#include "game/anim_events.h"
#include "game/asset_handlers.h"
#include "game/cutscene.h"
#include "game/game_state.h"
#include "game/game_callback3.h"
#include "game/script_commands.h"
#include "game/script_conditions.h"
#include "game/screen_effects.h"
#include "game/session.h"
#include "game/system_ui.h"
#include "game/ui.h"
#include "game/vehicle_block.h"
#include "game/vehicle_spawn.h"
#include "game/water_setup.h"
#include "game/world_clock.h"
#include "game/world_effects.h"
#include "game/world_groups.h"
#include "game/world_info.h"
#include "game/world_path.h"
#include "game/world_query.h"
#include "game/world_step.h"
#include "libraries/d3d.h"
#include "libraries/havok.h"
#include "libraries/xam.h"
#include "libraries/xmedia.h"
#include "libraries/xui.h"
#include "platform/platform.h"

WorldSlot g_worldSlots[kWorldSlotCount];                                    // 0x82E18154
int32_t g_placementShuffleCount;                                            // 0x82E0B6FC
int32_t g_placementSwapCount;                                               // 0x82E0B6A8
PlacementSwap g_placementSwaps[32];                                         // 0x82E0B628
PlacementShuffle g_placementShuffles[4];                                    // 0x82E0B6AC
void (*g_worldLoadHook)();                                                  // 0x82E0B5AC
WorldSlot* g_currentWorldSlot;                                              // 0x82E181F4
WorldSlot* g_activeWorldSlot;                                               // 0x82E181F8
void (*g_worldsSteppedHook)(GameWorld* world);                              // 0x82E18214
uint8_t g_isWorldLoading;                                                   // 0x82E198D2
void (*g_levelsUpdatedHook)(GameWorld* world);                              // 0x82E18218
float g_depthOfFieldRanges[5] = {0.0f, 0.0f, 0.0f, 0.0f, 0.8f};             // 0x82D9B9D4
float g_environmentColorScales[6] = {1.0f, 0.1f, 1.0f, -0.1f, 0.4f, 0.07f}; // 0x82D993D0
float g_depthOfFieldFadeEnd;                                                // 0x82D9B9E8
float g_depthOfFieldFadeStart;                                              // 0x82D9B9EC
EnvironmentConstants g_environmentConstants;                                // 0x82E0AF40
WorldPendingTaskLink g_pendingTasks;                                        // 0x82E0B5A4
void (*g_worldScriptIdHook)(AssetId* id);                                   // 0x82E0B5B0
void (*g_worldScriptHook)(void* script);                                    // 0x82E0B5B4

// The Xbox steps back 0x38 from the link; here it's the native offset of sceneLink.
SceneListObject* SceneListObject::FromLink(Link* link)
{
    return reinterpret_cast<SceneListObject*>(reinterpret_cast<uint8_t*>(link) -
                                                    offsetof(SceneListObject, sceneLink));
}

WorldObject* WorldObject::FromLink(WorldLink* link)
{
    return reinterpret_cast<WorldObject*>(reinterpret_cast<uint8_t*>(link) - offsetof(WorldObject, link));
}

// 0x821072E8. The buckets WorldObjectHolder_QueryWorld visits (6, 20 and 25).
const int32_t kBucketQueriesWorld[kWorldObjectBuckets] = {
    0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0,
};

// 0x8225A2A0. Calls QueryWorld on the flagged buckets' objects, then on pending objects bound for one.
void WorldObjectHolder_QueryWorld(WorldObjectHolder* objects)
{
    WorldObjects* lists = objects->objects;
    for (int bucket = 0; bucket < kWorldObjectBuckets; ++bucket)
    {
        if (!kBucketQueriesWorld[bucket])
            continue;
        for (WorldLink* link = lists->buckets[bucket].next; link; link = link->next)
            WorldObject::FromLink(link)->QueryWorld();
    }
    for (WorldLink* link = lists->pending.next; link; link = link->next)
    {
        WorldObject* object = WorldObject::FromLink(link);
        if (kBucketQueriesWorld[object->bucket])
            object->QueryWorld();
    }
}

// 0x8238E848. Splits the hkpWorld's marked islands while isActive is set; the rest is Havok housekeeping.
void WorldPhysics_SplitIslands(WorldPhysics* block)
{
    if (!block->isActive || !block->havokWorld)
        return;
    HavokWorld_TidyBroadPhase(block->havokWorld);
    HavokMemory_FreeUnusedPages(g_sharedHavokMemory);
    hkpWorld_SplitAllMarkedIslands(block->havokWorld);
}

// 0x8220B828. Hands the message to every object in the 0x7FC list, keeping the loading screen alive between.
void World_SendToObjects(GameWorld* world, void* message)
{
    const bool pump = LoadingScreen_ShouldPump();
    for (WorldObjectEntry* entry = InlineArray_Begin<WorldObjectEntry>(world->objects);
         entry < InlineArray_End<WorldObjectEntry>(world->objects); ++entry)
    {
        if (pump)
            LoadingScreen_KeepAlive();
        entry->object->HandleMessage(message);
    }
}

SceneListObject* SceneListObject::FromUpdateLink(WorldLink* link)
{
    return reinterpret_cast<SceneListObject*>(reinterpret_cast<uint8_t*>(link) -
                                                    offsetof(SceneListObject, updateLink));
}

WorldEntityObject* WorldEntityObject::FromLink(WorldLink* link)
{
    return reinterpret_cast<WorldEntityObject*>(reinterpret_cast<uint8_t*>(link) -
                                                          offsetof(WorldEntityObject, insertLink));
}

WorldEntityObject* WorldEntityObject::FromRemovalLink(WorldLink* link)
{
    return reinterpret_cast<WorldEntityObject*>(reinterpret_cast<uint8_t*>(link) -
                                                          offsetof(WorldEntityObject, removalLink));
}

SceneControlObj* SceneControlObj::FromDestroyLink(WorldLink* link)
{
    return reinterpret_cast<SceneControlObj*>(reinterpret_cast<uint8_t*>(link) - offsetof(SceneControlObj, destroyLink));
}

// 0x821DB5B0. Casts from listenerPosition to a point 1 above clusterPosition; on a hit, casts back from 6 past it to
// find the blocker's far side, and sets the occlusion targets targetOcclusion and targetVolume by how thick it is.
void WorldQuery_TestAudioOcclusion(WorldQuery* entry, void* event)
{
    static const float kProbe = 6.0f; // flt_82E2DF24, from flt_82108A18
    auto* const query = static_cast<AudioOcclusionQuery*>(event);
    const float* const source = query->listenerPosition;
    const float* const target = query->clusterPosition;
    Vector3_Set(query->nearHit, target[0], target[1], target[2]);
    Vector3_Set(query->farHit, source[0], source[1], source[2]);
    query->hasNearHit = 0;
    query->hasFarHit = 0;
    Vec4 from{source[0], source[1], source[2], 0.0f};
    Vec4 to{target[0], target[1] + 1.0f, target[2], 0.0f};
    const Vec4 raised = to;

    float occlusion = 0.0f;
    float level = 1.0f;
    if (WorldQuery_CastRay(entry, &from, &to, 4, 1, 0))
    {
        query->hasNearHit = 1;
        Vector3_Set(query->nearHit, to.x, to.y, to.z);
        const Vec4 hit = to;
        const Vec4 d{raised.x - hit.x, raised.y - hit.y, raised.z - hit.z, raised.w - hit.w};
        const float lengthSq = d.x * d.x + d.y * d.y + d.z * d.z;
        const float inverse = lengthSq == 0.0f ? 0.0f : 1.0f / std::sqrt(lengthSq);
        from = Vec4{hit.x + d.x * inverse * kProbe, hit.y + d.y * inverse * kProbe, hit.z + d.z * inverse * kProbe,
                    hit.w + d.w * inverse * kProbe};
        occlusion = 0.5f;
        level = 0.75f;
        if (WorldQuery_CastRay(entry, &from, &to, 4, 1, 0))
        {
            query->hasFarHit = 1;
            Vector3_Set(query->farHit, to.x, to.y, to.z);
            const float dx = hit.x - to.x;
            const float dy = hit.y - to.y;
            const float dz = hit.z - to.z;
            float thickness = std::fabs(std::sqrt(dx * dx + dy * dy + dz * dz));
            if (thickness > 0.01f)
            {
                thickness = std::min(thickness, 4.0f);
                const float t = Math_Remap(thickness, 0.01f, 4.0f, 0.0f, 1.0f);
                occlusion = t * 0.4f + 0.1f;
                level = 0.95f - t * 0.2f;
            }
        }
    }
    query->targetVolume = level;
    query->unk2C = 0;
    query->targetOcclusion = occlusion;
}

namespace
{
// The Xbox size of each message type, from the {name, size} table at 0x821051F8.
constexpr uint8_t kObjMsgSizes[kObjMsgTypeCount] = {
    4,    4,    4,    4,    8,    8,    8,    0xC,  4,    8,    0x14, 0x10, 8,    4,    4,    0x40, 0x20,
    0x10, 4,    4,    8,    4,    4,    0xC,  0x50, 8,    0x30, 8,    8,    0xC,  0x20, 0x30, 0x10, 8,
    8,    0x18, 0xC,  0x10, 0x20, 0x30, 0x50, 4,    0xC,  0x30, 0xC,  8,    0x60, 0x14, 0x10, 0xC,  4,
    0x10, 4,    4,    0xC,  0x20, 8,    8,    8,    8,    0x1C, 8,    0x60, 4,    8,    4,    4,    8,
    4,    0xC,  8,    4,    4,    0x14, 0x20, 0xC,  0x10, 8,    0xC,  8,    8,    4,    0x14, 4,    0xC,
    0x60, 4,    4,    0x10, 4,    0xC,  0x20, 4,    0x30, 8,    0x10, 0x60, 4,    4,    4,    0x4C, 0x40,
    8,    0xC,  8,    0xC,  4,    4,    8,    8,    8,    8,    0xC,  0x1C, 0x10, 8,    8,    0x14, 0xC,
    0xC,  0xC,  4,    8,    8,    8,    8,    4,    4,    4,    8,    4,    0xC,  8,    0xC,  8,    8,
    8,    0xC,  0xC,  0x10, 4,    8,    4,    8,    8,    0x20, 0xC,  0x14, 8,    0xC,  8,    0x20, 8,
    8,    0xC,  8,    0xC,  0x14, 8,    8,    0xC,  0xC,  8,    4,    0x40, 0x30, 4,    0x14, 8,    0x10,
    8,    8,    0xC,  4,    0xC,  4,    0x20, 4,    8,    8,    4,    0x30, 0x30, 0xC,  0xC,  0xC,  0xC,
    8,    0x30, 0x30, 0x14, 8,    0xC,  0x20, 0x30, 0x40, 0x10, 0x10, 0x10, 0xC,  4,    8,    0x10, 0x10,
    0xC,  0xC,  0x10, 8,    8,    8,    4,    8,    8,    0x14, 4,    4,    4,    0xC,  0xC,  0x1C, 0x14,
    0x20, 8,    0xC,  8,    0x30, 0xC,  0xC,  8,    8,    0xC,  8,    0x10, 0xC,  0x18, 0xC,  8,    0x2C,
    0x18, 8,    0x60, 4,    0xC,  0xC,  0x14, 0xC,  8,    4,    4,    4,    4,    0xC,  0x18, 0x14, 0x30,
    8,    8,    0x10, 0x10, 4,    0xC,  0xC,  8,    8,    8,    8,    8,    8,    8,    8,    0x18, 8,
    0x18, 8,    0x10, 0x20, 0xC,  8,    4,    8,    8,    4,    0xC,  0x10, 8,    0xC,  0x1C, 8,    0xC,
    0xC,  8,    0xC,  0xC,  0x14, 0xC,  0x30, 0x14, 0x30, 0x10, 0xC,  4,    0x60, 4,    0x30, 0x14, 0x10,
    8,    0xC,  0xC,  0xC,  0xC,  0x10, 4,    8,    4,    4,    0xC,  0x18, 0x14, 8,    8,    0xC,  0x20,
    0xC,  0xC,  0x10, 8,    8,    0x10, 8,    4,    8,    8,    0xC,  0xC,  0xC,  8,    0xC,  0x50, 0xC,
};

constexpr uint32_t kWorldJobQueue = 5;

// The scaled frame time of a world whose clock isn't held.
float WorldFrameTime(const GameWorld* world)
{
    return world->clock.stopTime <= 0.0f ? world->clock.timeScale * g_frameTime : 0.0f;
}

Vec4 ScaleVec4(const Vec4& v, float scale)
{
    return {v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

// Steps the enclosedAreas entries, dropping each one whose boxes have emptied.
void UpdateEnclosedAreas(GameWorld* world)
{
    InlineArray& entries = world->enclosedAreas;
    size_t offset = 0;
    size_t end = entries.end - entries.data;
    while (offset < end)
    {
        auto* entry = reinterpret_cast<EnclosedArea*>(entries.data + offset);
        EnclosedArea_Update(world, entry);
        if (!entry->boxes.count)
        {
            InlineArray_Free(&entry->boxes);
            InlineArray_Free(&entry->members);
            InlineArray_Remove(&entries, entry);
            end -= entries.elementSize;
            continue;
        }
        offset += entries.elementSize;
    }
}

// Posts the world's 0x9C0 job with its two item lists to queue 5.
void PostWorldJob(GameWorld* world)
{
    WorldNavigation& job = world->navigation;
    auto* message = static_cast<JobMessage*>(Mem_AllocZeroed(64));
    message->type = kJobRunPathQueries;
    message->senderSlot = ThreadRegistry_GetSlot(platform::CurrentThreadId());
    message->queueIndex = kWorldJobQueue;
    message->args[0] = reinterpret_cast<uintptr_t>(&job);
    message->args[1] = reinterpret_cast<uintptr_t>(job.stepQueries.data);
    message->args[2] = job.stepQueries.count;
    message->args[3] = reinterpret_cast<uintptr_t>(job.findQueries.data);
    message->args[4] = job.findQueries.count;
    std::atomic_thread_fence(std::memory_order_release);
    platform::QueuePush(g_jobQueues[kWorldJobQueue], message);
}

// State 1 only: hands out the shape references, sets gravity, and steps the world's objects.
void UpdatePlaying(GameWorld* world)
{
    BreakOffPartsRegistry* shapes = world->physics.breakOffParts;
    if (shapes->brokenPartCount > 0)
    {
        WorldMessageRange message;
        WorldMessage_Init(&message, kObjMsgAvatarDeleteShapeReferences);
        message.begin = shapes->brokenParts;
        message.end = shapes->brokenParts + shapes->brokenPartCount;
        for (WorldObjectEntry* it = InlineArray_Begin<WorldObjectEntry>(world->objects);
             it < InlineArray_End<WorldObjectEntry>(world->objects); ++it)
            it->object->HandleMessage(&message);
        shapes->brokenPartCount = 0;
    }
    if (world->gravityChanged && world->gravityWorld->physics.havokWorld)
    {
        const Vec4 gravity = world->gravity;
        hkpWorld_SetGravity(world->gravityWorld->physics.havokWorld, &gravity);
        world->gravityChanged = 0;
    }

    g_canPumpNetwork = 0;
    World_LateStepEntities(&world->objectsWorld);
    g_canPumpNetwork = 1;
    for (SceneListObject::Link* link = world->sceneObjects.next; link;)
    {
        SceneListObject* object = SceneListObject::FromLink(link);
        link = link->next;
        object->LateStep(world->messageWorld);
    }
    WorldObjectHolder_QueryWorld(world->objectHolder);
    UpdateEnclosedAreas(world);
    WorldActorGroups_Update(&world->actorGroups);
}

// Begins the 0x524 objects and the 0x888 array, then steps and empties both.
void UpdateSceneObjects(GameWorld* world)
{
    World_BeginSceneObjects(world); // inlined on the Xbox
    World_BeginObjects(world); // likewise
    InlineArray& actors = world->updatedObjects;

    GameWorld* owner = world->messageWorld;
    const float ownerTime = WorldFrameTime(owner);
    while (WorldLink* link = world->steppedSceneObjects.next)
    {
        UnlinkWorldLink(link);
        SceneListObject::FromUpdateLink(link)->Step(owner, ownerTime);
    }

    if (actors.end != actors.data)
    {
        GameWorld* actorWorld = world->objectsWorld;
        auto** end = InlineArray_End<WorldEntityObject*>(actors);
        for (auto** it = InlineArray_Begin<WorldEntityObject*>(actors); it < end; ++it)
        {
            WorldEntityObject* actor = *it;
            if (actor->removalLink.prev)
                continue;
            actor->frameTime = actor->timeScale * WorldFrameTime(actorWorld);
            actor->Step(actorWorld);
        }
        actors.count = 0;
        actors.end = actors.data;
    }
}

// Drains the active world's audio events into the entry WorldQueries_ClaimQuery gives.
void DrainAudioEvents(GameWorld* world)
{
    GameWorld* active = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    if (!active)
        return;
    const uint32_t workspace = active->audioWorkspace;
    Audio_BeginOcclusionQueries(workspace);
    if (void* event = Audio_GetNextOcclusionQuery(workspace))
    {
        WorldQuery* entry = WorldQueries_ClaimQuery(world->queries);
        entry->collisionLayers = 26;
        do
        {
            WorldQuery_TestAudioOcclusion(entry, event);
            event = Audio_GetNextOcclusionQuery(workspace);
        } while (event);
        entry->ignored.count = 0;
        entry->ignored.end = entry->ignored.data;
        entry->world->objectGrid.slotsInUse[entry->slot] = 0;
    }
    Audio_EndOcclusionQueries(workspace);
}

// Runs the current environment record's fogBlendTimer.
void UpdateEnvironmentTimer(WorldEnvironment* environment, float frameTime)
{
    WorldEnvironmentRecord& record = environment->records[environment->recordIndex];
    if (record.fogBlendTime <= 0.0f)
        return;
    if (record.fogBlendMode == 0)
    {
        record.fogBlendMode = environment->challengeStarted != 0;
    }
    else if (record.fogBlendMode == 1 && !environment->challengeStarted && !(record.fogBlendBackTime <= 0.0f))
    {
        record.fogBlendTime = record.fogBlendBackTime;
        record.fogBlendTimer = 0.0f;
        record.fogBlendMode = 2;
    }
    if (record.fogBlendMode)
        record.fogBlendTimer += frameTime;
}
// Counts down the world's held assets, releasing each one whose count runs out, then steps its objects.
void UpdateWorldObjects(WorldObjectHolder* objects, float frameTime)
{
    InlineArray& holds = objects->assetHolds;
    size_t offset = 0;
    while (holds.data + offset < holds.end)
    {
        auto* hold = reinterpret_cast<WorldAssetHold*>(holds.data + offset);
        if (hold->framesLeft-- <= 1)
        {
            Asset_Release(hold->asset);
            InlineArray_RemoveUnordered(&holds, hold); // the last entry now sits here
            continue;
        }
        offset += holds.elementSize;
    }
    WorldObjects_Update(objects->objects, frameTime, objects->world->bufferIndex);
}

void ApplyActiveWorld(const GameWorld* world)
{
    WorldEnvironment_Apply(world->environment);
    const WorldDepthOfField* values = world->depthOfField;
    g_depthOfFieldFadeEnd = values->fadeEnd;
    g_depthOfFieldFadeStart = values->fadeStart;
    const float* source = values->usesOverride ? values->overrideRanges : values->ranges;
    for (int i = 0; i < 5; ++i)
        g_depthOfFieldRanges[i] = source[i];
}
} // namespace

namespace
{
struct WorldMessageLeftEnclosedArea : WorldMessage // objMsgId_Avatar_LeftEnclosedArea, 8 bytes on the Xbox
{
    EnclosedAreaBox* box;
};
struct WorldMessageInEnclosedAccessPoint : WorldMessage // objMsgId_Avatar_InEnclosedAccessPoint, 12 on the Xbox
{
    EnclosedArea* group;
    EnclosedAreaBox* box;
};

bool EnclosedBoxContains(const EnclosedAreaBox* box, const Vec4& p)
{
    return p.x >= box->lowCorner.x && p.y >= box->lowCorner.y && p.z >= box->lowCorner.z && box->highCorner.x >= p.x &&
           box->highCorner.y >= p.y && box->highCorner.z >= p.z;
}

float EnclosedBoxFacing(const EnclosedAreaBox* box, const Vec4& p)
{
    return box->facing.x * p.x + box->facing.y * p.y + box->facing.z * p.z;
}
} // namespace

// 0x8238B5C0
void EnclosedArea_Update(GameWorld* world, EnclosedArea* group)
{
    auto* const boxesEnd = InlineArray_End<EnclosedAreaBox>(group->boxes);
    for (auto* box = InlineArray_Begin<EnclosedAreaBox>(group->boxes); box < boxesEnd; ++box)
    {
        if (!box->isRemoved)
        {
            EnclosedAreaBox_Update(world, group, box);
            continue;
        }

        while (box->occupants.count)
            InlineArray_Remove(&box->occupants, box->occupants.data);

        auto* const entriesEnd = InlineArray_End<EnclosedAreaSegment>(world->enclosedAreaSegments);
        for (auto* entry = InlineArray_Begin<EnclosedAreaSegment>(world->enclosedAreaSegments); entry < entriesEnd; ++entry)
        {
            if (entry->box != box)
                continue;
            auto* other = InlineArray_Begin<EnclosedAreaSegment>(world->enclosedAreaSegments);
            while (other < entriesEnd && other->owner != entry)
                ++other;
            // The Xbox writes these through null when no entry points back.
            if (other == entriesEnd)
                continue;
            other->box = nullptr;
            other->area = nullptr;
            other->end = entry->end;
            other->start = entry->end;
        }

        void* const physics = t_threadContext.world;
        if (physics && box->phantom)
        {
            if (HavokEntity_World(box->phantom))
                hkpWorld_RemovePhantom(physics, box->phantom);
            if (box->phantom)
            {
                hkReferencedObject_removeReference(box->phantom);
                box->phantom = nullptr;
            }
        }
        InlineArray_Free(&box->occupants);
        InlineArray_Remove(&group->boxes, box);
        return;
    }
}

// 0x8238B2E8. Takes the entity out of every group's members and every box's items.
void EnclosedAreas_RemoveEntity(InlineArray* groups, Entity* entity)
{
    using Item = EnclosedAreaOccupant;
    for (auto* group = InlineArray_Begin<EnclosedArea>(*groups);
         group < InlineArray_End<EnclosedArea>(*groups); ++group)
    {
        for (size_t i = 0; i < group->members.count;)
        {
            Entity** const member = InlineArray_Begin<Entity*>(group->members) + i;
            if (*member == entity)
                InlineArray_Remove(&group->members, member);
            else
                ++i;
        }
        for (auto* box = InlineArray_Begin<EnclosedAreaBox>(group->boxes);
             box < InlineArray_End<EnclosedAreaBox>(group->boxes); ++box)
        {
            for (size_t i = 0; i < box->occupants.count;)
            {
                Item* const item = InlineArray_Begin<Item>(box->occupants) + i;
                if (item->entity == entity)
                    InlineArray_Remove(&box->occupants, item);
                else
                    ++i;
            }
        }
    }
}

// 0x8238B3A8. The message carries no box.
void EnclosedArea_AddEntity(EnclosedArea* group, Entity* entity)
{
    const auto* const owner = reinterpret_cast<const GameWorld*>(entity->world);
    if (!owner || entity != owner->background)
        *static_cast<Entity**>(InlineArray_Push(&group->members)) = entity;
    WorldMessageInEnclosedAccessPoint message;
    WorldMessage_Init(&message, kObjMsgAvatarInEnclosedAccessPoint);
    message.group = group;
    message.box = nullptr;
    reinterpret_cast<WorldActorObject*>(entity)->HandleMessage(&message);
}

// 0x8238B1C8. The split vehicle joins each group the vehicle is in and each box holding it, told of each in turn.
void EnclosedAreas_AddSplitVehicle(InlineArray* groups, Entity* vehicle, Entity* split)
{
    using Item = EnclosedAreaOccupant;
    auto* const target = reinterpret_cast<WorldActorObject*>(split);
    for (EnclosedArea* group = InlineArray_Begin<EnclosedArea>(*groups);
         group < InlineArray_End<EnclosedArea>(*groups); ++group)
    {
        for (Entity** it = InlineArray_Begin<Entity*>(group->members); it < InlineArray_End<Entity*>(group->members); ++it)
        {
            if (*it != vehicle)
                continue;
            *static_cast<Entity**>(InlineArray_Push(&group->members)) = split;
            WorldMessageInEnclosedAccessPoint message;
            WorldMessage_Init(&message, kObjMsgAvatarInEnclosedAccessPoint);
            message.group = group;
            message.box = nullptr;
            target->HandleMessage(&message);
            break;
        }
        for (EnclosedAreaBox* box = InlineArray_Begin<EnclosedAreaBox>(group->boxes);
             box < InlineArray_End<EnclosedAreaBox>(group->boxes); ++box)
        {
            for (const Item* item = InlineArray_Begin<Item>(box->occupants); item < InlineArray_End<Item>(box->occupants);
                 ++item)
            {
                if (item->entity != vehicle)
                    continue;
                auto* const added = static_cast<Item*>(InlineArray_Push(&box->occupants));
                added->overlapState = 1;
                added->entity = split;
                WorldMessageInEnclosedAccessPoint message;
                WorldMessage_Init(&message, kObjMsgAvatarInEnclosedAccessPoint);
                message.group = group;
                message.box = box;
                target->HandleMessage(&message);
                break;
            }
        }
    }
}

// 0x8238B718
void EnclosedAreaBox_Update(GameWorld* world, EnclosedArea* group,
                                  EnclosedAreaBox* box)
{
    using Item = EnclosedAreaOccupant;
    void* const phantom = box->phantom;
    if (!HavokEntity_World(phantom))
    {
        hkpWorld_AddPhantom(t_threadContext.world, phantom);
        return;
    }

    size_t index = 0;
    while (index < box->occupants.count)
    {
        Item* const item = InlineArray_Begin<Item>(box->occupants) + index;
        if (item->overlapState == 2)
        {
            Entity* const object = item->entity;
            if (EnclosedBoxContains(box, object->position))
            {
                item->overlapState = 1; // overwritten with 2 below, as on the Xbox
            }
            else if (EnclosedBoxFacing(box, object->position) > box->planeDistance)
            {
                InlineArray_Remove(&box->occupants, item);
                break;
            }
            else
            {
                auto* const membersEnd = InlineArray_End<Entity*>(group->members);
                auto* member = InlineArray_Begin<Entity*>(group->members);
                while (member < membersEnd && *member != object)
                    ++member;
                if (member < membersEnd)
                {
                    InlineArray_Remove(&group->members, member);
                    WorldMessageLeftEnclosedArea message;
                    WorldMessage_Init(&message, kObjMsgAvatarLeftEnclosedArea);
                    message.box = box;
                    reinterpret_cast<WorldActorObject*>(object)->HandleMessage(&message);
                    InlineArray_Remove(&box->occupants, item);
                    // The Xbox then sets the item before to 2, which it already is (or writes before the array).
                    continue;
                }
            }
        }
        item->overlapState = 2;
        ++index;
    }

    for (int32_t i = 0; i < HavokPhantom_OverlapCount(phantom); ++i)
    {
        auto* const object = static_cast<Entity*>(HavokPhantom_OverlapUserData(phantom, i));
        if (!object)
            continue;
        auto* const itemsEnd = InlineArray_End<Item>(box->occupants);
        auto* item = InlineArray_Begin<Item>(box->occupants);
        while (item < itemsEnd && item->entity != object)
            ++item;
        if (item < itemsEnd)
        {
            item->overlapState = 1;
            continue;
        }

        // The Xbox reads the entity's world here.
        auto* const owner = reinterpret_cast<GameWorld*>(object->world);
        if (!owner || object != owner->background)
        {
            auto* const added = static_cast<Item*>(InlineArray_Push(&box->occupants));
            added->entity = object;
            added->overlapState = 1;
        }
        if (object->area)
            continue;
        if (!owner || object != owner->background)
            *static_cast<Entity**>(InlineArray_Push(&group->members)) = object;
        // The Xbox reads owner->background here without the null check.
        if (object != owner->background)
        {
            WorldMessageInEnclosedAccessPoint message;
            WorldMessage_Init(&message, kObjMsgAvatarInEnclosedAccessPoint);
            message.group = group;
            message.box = box;
            reinterpret_cast<WorldActorObject*>(object)->HandleMessage(&message);
        }
    }

    auto* const entriesEnd = InlineArray_End<EnclosedAreaSegment>(world->enclosedAreaSegments);
    for (auto* entry = InlineArray_Begin<EnclosedAreaSegment>(world->enclosedAreaSegments); entry < entriesEnd; ++entry)
    {
        if (!Aabb_IntersectsSegment(&entry->start, &entry->end, &box->lowCorner, &box->highCorner))
            continue;
        const Vec4& point = entry->end;
        if (EnclosedBoxContains(box, point))
        {
            entry->box = box;
            entry->area = group;
            continue;
        }
        if (EnclosedBoxFacing(box, point) > box->planeDistance)
        {
            const float dx = point.x - entry->start.x;
            const float dy = point.y - entry->start.y;
            const float dz = point.z - entry->start.z;
            constexpr float kReachSquared = 200.0f; // flt_82102C38
            entry->area = !(dx * dx + dy * dy + dz * dz >= kReachSquared) ? group : nullptr;
        }
        else
        {
            entry->area = nullptr;
        }
        entry->box = nullptr;
    }
}

// 0x821BE050. Removes each object on the 0x8DC list the first time round and frees it the next, or at once with force.
void World_FreeLeavingObjects(GameWorld* world, bool force)
{
    WorldLink* link = world->leavingObjects.next;
    if (!link)
        return;
    GameWorld* const scene = world->objectsWorld;
    const bool pump = LoadingScreen_ShouldPump();
    bool fromWorkers = false;
    do
    {
        WorldEntityObject* const object = WorldEntityObject::FromRemovalLink(link);
        link = link->next;
        if (!object->framesSinceRemoval)
            World_RemoveObject(world, object);
        if (object->framesSinceRemoval == 1 || force)
        {
            if (!fromWorkers)
            {
                fromWorkers = true;
                WorldRenderer_DevicesFromWorkers(scene->renderer);
            }
            Object_DestroyAndFree(object);
        }
        else
        {
            ++object->framesSinceRemoval;
        }
        if (pump)
            LoadingScreen_KeepAlive();
    } while (link);
    WorldRenderer_DevicesToWorkers(scene->renderer);
}

// 0x82394530. Announces the object's removal, stops its sounds, detaches the emitters on it and drops its 0x7FC entry.
void World_RemoveObject(GameWorld* world, WorldEntityObject* object)
{
    GameWorld* const scene = world->objectsWorld;
    WorldMessageAvatarInserted removed; // the same shape, 12 bytes on the Xbox
    WorldMessage_Init(&removed, kObjMsgSceneAvatarRemoved);
    removed.world = scene;
    removed.object = object;
    if (!(object->stateFlags & 4))
    {
        for (WorldObjectEntry* other = InlineArray_Begin<WorldObjectEntry>(scene->objects);
             other < InlineArray_End<WorldObjectEntry>(scene->objects); ++other)
        {
            if (other->object != object)
                other->object->HandleMessage(&removed);
        }
    }
    WorldMessages_Post(scene, &removed);
    WorldObjectHolder_SendMessage(scene->objectHolder, &removed);
    object->HandleMessage(&removed);
    object->sceneState = 5;
    if (object->isDialogActor)
    {
        GameWorld* const owner = object->world;
        for (EntitySound& sound : object->soundSlots)
            AudioEmitter_Release(&sound.handle, true, 0);
        Audio_StopEntitySoundsInWorkspace(reinterpret_cast<const Entity*>(object), owner->audioWorkspace);
    }
    object->world = nullptr;

    auto* const attached = reinterpret_cast<Entity*>(object);
    for (ParticleEmitterTable* table : scene->particles.tables)
    {
        for (int32_t i = 0; i < table->count; ++i)
        {
            ParticleEmitter* const emitter = table->entries[i];
            if (emitter && emitter->entity == attached)
            {
                emitter->spawnInterval = -1.0f;
                emitter->entity = nullptr;
            }
        }
    }

    if (g_nodeRemovedHook)
        g_nodeRemovedHook(scene, object);
    TreeNode_RemovePromoteChildren(&object->node);
    for (WorldObjectEntry* entry = InlineArray_Begin<WorldObjectEntry>(world->objects);
         entry < InlineArray_End<WorldObjectEntry>(world->objects); ++entry)
    {
        if (entry->object == object)
        {
            InlineArray_RemoveUnordered(&world->objects, entry);
            return;
        }
    }
}

// 0x822EE020. Unlinks the node from its parent's children, handing its own children to the parent in its place.
void TreeNode_RemovePromoteChildren(EntityNode* node)
{
    EntityNode* const parent = node->parent;
    if (!parent)
        return;
    EntityNode* before = nullptr;
    for (EntityNode* child = parent->firstChild; child; child = child->nextSibling)
    {
        if (child->nextSibling == node)
        {
            before = child;
            break;
        }
    }
    EntityNode*& slot = before ? before->nextSibling : parent->firstChild;
    slot = node->nextSibling;
    if (EntityNode* child = node->firstChild)
    {
        EntityNode* last = nullptr;
        for (; child; child = child->nextSibling)
        {
            child->parent = parent;
            last = child;
        }
        slot = node->firstChild;
        last->nextSibling = node->nextSibling;
    }
    node->parent = nullptr;
    node->nextSibling = nullptr;
    node->firstChild = nullptr;
}

// 0x82B48C00
void Audio_StopEntitySoundsInWorkspace(const Entity* entity, uint32_t workspace)
{
    R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->StopEntitySounds(entity);
}

// 0x82301340
LinkedWorldObject::LinkedWorldObject(GameWorld* world, int32_t bucket)
{
    this->bucket = bucket;
    this->world = world;
    radius = 16.0f;
    flags = 0;
    drawDistance = 500.0f;
    framesUntilDelete = 0;
    isShown = 1;
    isShownSecond = 1;
    isStepped[0] = 0;
    isStepped[1] = 0;
    center = {};
    link = {};
    PushWorldLink(&world->objectHolder->objects->pending, &link);
}

// 0x82301430. Unlinks itself, then drops its type 0 script handle and replay object like LevelScript_ReleaseEffect with event 82.
LinkedWorldObject::~LinkedWorldObject()
{
    UnlinkWorldLink(&link);
    LevelScript* script = Level_CurrentScript();
    if (script && script->keepsHandles && !script->isReplay)
    {
        ScriptHandles* const handles = &script->handles;
        if (ScriptHandle* const entry = ScriptHandles_Find(handles, this, 0))
        {
            if (script->isRecording)
            {
                uint32_t id = entry->id;
                script->recorder->RecordEvent(script, kLevelScriptEventStopWorldEffect, &id);
            }
            ScriptHandles_Remove(handles, entry);
        }
    }
    script = Level_CurrentScript();
    if (!script || !script->isReplay)
        return;
    if (const ReplayObject* const object = ReplayObjects_FindByKey(script, this))
        ReplayObjects_Destroy(script, object->id);
}

void* LinkedWorldObject::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void LinkedWorldObject::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x821C55F0. Walks the slots from the last; the active one also applies its environment.
void Levels_Update()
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
            float frameTime = 0.0f;
            if (world->state == 1 && world->clock.stopTime <= 0.0f)
                frameTime = world->clock.timeScale * g_frameTime;
            if (world->objectHolder)
            {
                UpdateWorldObjects(world->objectHolder, frameTime);
                active = g_activeWorldSlot;
            }
        }
        if (active == slot)
        {
            ApplyActiveWorld(slot->world);
            active = g_activeWorldSlot;
        }
    }
    g_currentWorldSlot = active;
    if (g_levelsUpdatedHook)
        g_levelsUpdatedHook(active->world);
}

namespace
{
// The queues hold pointers; each is emptied once handled.
void** QueueBegin(InlineArray& queue)
{
    return reinterpret_cast<void**>(queue.data);
}

void** QueueEnd(InlineArray& queue)
{
    return reinterpret_cast<void**>(queue.end);
}

void ClearQueue(InlineArray& queue)
{
    queue.count = 0;
    queue.end = queue.data;
}

// Hands a rigid body's owner a message, as its class does with every other.
void SendToOwner(Entity* owner, WorldMessage* message)
{
    owner->objectClass->handleMessage(reinterpret_cast<Object*>(owner), message);
}
} // namespace

// 0x8238DDD8. Sends EscapedBackground to the listed objects and frees particles on the listed bodies.
void WorldBorder_NotifyEscaped(WorldBorder* lists, GameWorld* world)
{
    for (int32_t i = 0; i < lists->leftOwnerCount; ++i)
    {
        Entity* const owner = lists->leftOwners[i];
        if (owner->world)
        {
            WorldMessage message;
            WorldMessage_Init(&message, kObjMsgAvatarEscapedBackground);
            SendToOwner(owner, &message);
        }
    }
    lists->leftOwnerCount = 0;
    for (int32_t i = 0; i < lists->leftBodyCount; ++i)
        ParticleEmitters_FreeParticlesWithBody(&world->particles, lists->leftBodies[i]);
    lists->leftBodyCount = 0;
}

// 0x821BDA30. Hands the queued Havok work to this thread's hkpWorld; each queue is emptied either way.
void WorldPhysics_FlushQueues(WorldPhysics* block, GameWorld* world)
{
    void* const physics = t_threadContext.world;
    if (block->bodiesToAdd.count && physics)
    {
        for (void** body = QueueBegin(block->bodiesToAdd); body < QueueEnd(block->bodiesToAdd); ++body)
        {
            hkpWorld_AddEntity(physics, *body, 1);
            WorldMessageBody message;
            WorldMessage_Init(&message, kObjMsgAvatarSceneInsertHavok);
            message.body = *body; // the Xbox leaves this unset, but nothing queues a body here
            if (auto* const owner = static_cast<Entity*>(HavokEntity_UserData(*body)))
                SendToOwner(owner, &message);
        }
    }
    ClearQueue(block->bodiesToAdd);
    if (block->constraintsToAdd.count && physics)
    {
        for (void** constraint = QueueBegin(block->constraintsToAdd); constraint < QueueEnd(block->constraintsToAdd); ++constraint)
            hkpWorld_AddConstraint(physics, *constraint);
    }
    ClearQueue(block->constraintsToAdd);
    if (block->constraintsToRemove.count && physics)
    {
        for (void** constraint = QueueBegin(block->constraintsToRemove); constraint < QueueEnd(block->constraintsToRemove); ++constraint)
        {
            int32_t result;
            hkpWorld_RemoveConstraint(&result, physics, *constraint);
        }
    }
    ClearQueue(block->constraintsToRemove);
    if (block->bodiesToRemove.count && physics)
    {
        hkpWorld_RemoveEntityBatch(physics, QueueBegin(block->bodiesToRemove), block->bodiesToRemove.count);
        if (!world->isTearingDown)
        {
            for (void** body = QueueBegin(block->bodiesToRemove); body < QueueEnd(block->bodiesToRemove); ++body)
                World_AnnounceBodyRemoval(world, *body);
        }
    }
    ClearQueue(block->bodiesToRemove);
    if (block->actionsToAdd.count && physics)
    {
        for (void** action = QueueBegin(block->actionsToAdd); action < QueueEnd(block->actionsToAdd); ++action)
            hkpWorld_AddAction(physics, *action);
    }
    ClearQueue(block->actionsToAdd);
    if (block->actionsToRemove.count && physics)
    {
        for (void** action = QueueBegin(block->actionsToRemove); action < QueueEnd(block->actionsToRemove); ++action)
            hkpWorld_RemoveAction(physics, *action);
    }
    ClearQueue(block->actionsToRemove);
    if (block->phantomsToAdd.count && physics)
        hkpWorld_AddPhantomBatch(physics, QueueBegin(block->phantomsToAdd), block->phantomsToAdd.count);
    ClearQueue(block->phantomsToAdd);
    if (block->phantomsToRemove.count && physics)
        hkpWorld_RemovePhantomBatch(physics, QueueBegin(block->phantomsToRemove), block->phantomsToRemove.count);
    ClearQueue(block->phantomsToRemove);
}

// 0x821C9878. On a thread with an hkpWorld, finishes the posted physics step once.
void WorldPhysics_FinishStep(WorldPhysics* block, GameWorld* world)
{
    if (!t_threadContext.world || block->stepFinished)
        return;
    block->stepFinished = 1;
    Jobs_WaitForAcks();
    WorldBorder_NotifyEscaped(block->border, world);
    if (block->resetsBreakables)
    {
        WorldMessage message;
        WorldMessage_Init(&message, kObjMsgAvatarResetBreakable);
        World_SendToObjects(world, &message);
        block->resetsBreakables = 0;
    }
}

// 0x82244258. The cell holding the position, clamped into the grid.
WorldGridNode** World_GridGetCellAtPos(WorldGrid* grid, const Vec4* position)
{
    ScopedRecursiveLock lock(&grid->lock);
    const float coordinates[3] = {position->x, position->y, position->z};
    int32_t cell[3];
    for (int32_t axis = 0; axis < 3; ++axis)
    {
        const int32_t at = static_cast<int32_t>((coordinates[axis] - grid->lowCorner[axis]) / grid->cellSize[axis]);
        cell[axis] = std::min(std::max(at, 0), grid->cellCounts[axis] - 1);
    }
    return &grid->cells[(grid->cellCounts[1] * cell[2] + cell[1]) * grid->cellCounts[0] + cell[0]];
}

// 0x821E9998. Once the texture paint threads are done, updates the viewport cameras and streams the textures
// around them, outside multiplayer and while no transition model is up.
void WorldTextureStreaming_Update(WorldTextureStreaming* block)
{
    while (g_texturePaintThreads.load())
        LoadingScreen_KeepAlive();
    ScopedRecursiveLock paint(&g_texturePaintLock);
    ScopedRecursiveLock grid(&block->grid.lock);
    ScopedRecursiveLock lock(&g_streamedTextureLock);
    bool update = false;
    if (g_isOnline)
        static_cast<void>(g_partyParty->netObjects->localObjectsByClass.at(1)); // only its range check is left
    else
        update = true;
    if (!g_transitionModel && update)
    {
        CameraSystem_UpdateViewports();
        StreamedTexture_FlushReleaseQueue();
        if (!WorldTextureStreaming_UpdateCells(block))
            StreamedTextures_UpdateByDistance();
    }
}

// 0x8224B3A8. Posts the physics step to queue 5, with the frame time and a 60 Hz substep.
void WorldPhysics_StartStep(WorldPhysics* block, GameWorld* world, float frameTime)
{
    if (!block->isActive || !t_threadContext.world || !block->stepFinished)
        return;
    WorldPhysics_FlushQueues(block, world);
    block->stepFinished = 0;
    t_threadContext.pendingReplies = 5;
    auto* message = static_cast<JobMessage*>(Mem_AllocZeroed(64));
    message->type = kJobPhysicsStep;
    message->senderSlot = ThreadRegistry_GetSlot(platform::CurrentThreadId());
    message->queueIndex = kWorldJobQueue;
    message->values[0] = frameTime;
    message->values[1] = 0.016666668f;
    std::atomic_thread_fence(std::memory_order_release);
    platform::QueuePush(g_jobQueues[kWorldJobQueue], message);
}

// 0x8239FEA8. Stops and empties every entry, and empties both stacks and the start list.
void SceneStream_Reset(WorldMusic* block)
{
    for (MusicTrack& entry : block->tracks)
    {
        LevelScript_ReleaseHandle(entry.sound);
        Audio_StopCue(entry.sound, 0);
        entry.cue = 0;
        entry.volume = 1.0f;
        entry.sound = nullptr;
        entry.fadeStartVolume = 1.0f;
        entry.isTaken = 0;
        entry.fadeEndVolume = 1.0f;
        entry.ducksBackground = 0;
        entry.fadeTime = 0.0f;
        entry.ducksMusic = 0;
        entry.duckCount = 0;
        entry.isPaused = 0;
        entry.isPlaying = 0;
        entry.playsWhilePaused = 0;
        if (entry.zones)
        {
            Mem_Free(entry.zones);
            entry.zones = nullptr;
        }
    }
    for (int32_t& index : block->backgroundStack)
        index = -1;
    block->backgroundDepth = 0;
    for (int32_t& index : block->musicStack)
        index = -1;
    block->musicVolume = 1.0f;
    block->musicDepth = 0;
    block->backgroundVolume = 1.0f;
    block->tracksToStartCount = 0;
}

// 0x82392A90. Pauses or resumes the world's sounds; the top entry of each 0xB64 stack is resumed either way.
void World_PauseSounds(GameWorld* world, bool pause)
{
    Audio_PauseWorkspaceSounds(world->audioWorkspace, pause);
    WorldMusic* const block = world->music;
    const auto resume = [block](const int32_t* stack, int32_t depth) {
        if (!depth)
            return;
        MusicTrack& entry = block->tracks[stack[depth - 1]];
        if (entry.isPlaying && entry.playsWhilePaused)
        {
            Audio_PauseSound(entry.sound, false);
            entry.isPaused = 0;
        }
    };
    resume(block->musicStack, block->musicDepth);
    resume(block->backgroundStack, block->backgroundDepth);
}

// 0x82392B60. Frees the world's GPU memory and texture pools while another world runs, keeping what it needs to
// remake them in World_OnActivated; next is the level being loaded, or null.
void World_OnLeaving(GameWorld* world, const AssetId* next)
{
    WorldMessageWorld message{};
    WorldMessage_Init(&message, kObjMsgSceneStackDemotion);
    message.world = world;
    WorldMessages_Post(world, &message);
    World_SendToObjects(world, &message);
    if (next && Movie_SameAsset(&g_garageLevelId, next) && !world->level->gameId)
        World_RemoveLocalVehicles(world, nullptr, nullptr);
    Dialog_ClearAll(world->level->dialogQueue);
    World_PauseSounds(world, true);
    Audio_SuspendWorkspace(world->audioWorkspace);
    Audio_TickSystem(1.0f);
    Audio_UnloadIdleWavebanks();

    FxMotionBlur& blur = world->motionBlur;
    if (blur.vertexShader)
        Resource_UnbindVertexShaderAndRelease(&blur.vertexShader);
    if (blur.pixelShader)
        Resource_UnbindPixelShaderAndRelease(&blur.pixelShader);
    if (blur.lastFrame)
        Resource_UnbindAndRelease(&blur.lastFrame);
    if (g_isOnline)
        GarageBlockSets_Unload();
    if (WorldRenderer* const renderer = world->renderer)
    {
        WorldRenderer_Destroy(renderer);
        Mem_Free(renderer);
        world->renderer = nullptr;
    }

    D3DDevice* const device = g_device;
    const uint32_t fence = device->currentFence;
    device->frameFence = fence;
    D3DDevice_KickOff(device);
    D3D_BlockOnFence(fence);
    Render_ResetDeviceState();
    World_PrepareForLoad();
    StreamedTextures_ReleaseTops();
    {
        ScopedRecursiveLock lock(&g_texturePoolLock);
        world->texturePoolSize = g_texturePoolSize;
        world->texturePoolBlockCount = g_texturePoolBlockCount;
    }
    TexturePools_Create(0x100000, 1);

    if (EffectManager* const effects = world->effectManager; effects && !effects->blocksSpawning)
    {
        if (auto* const particles = static_cast<ParticleSystem*>(effects->systems[0]))
        {
            for (ParticleSystem::BufferNode* node = particles->firstBuffer; node; node = node->next)
            {
                GpuParticleBuffer* const buffer = node->buffer;
                if (buffer->isStopped)
                    continue;
                buffer->isStopped = 1;
                if (buffer->vertexBuffer)
                {
                    D3DResource_Release(buffer->vertexBuffer);
                    buffer->vertexBuffer = nullptr;
                }
                buffer->vertices = nullptr;
                if (buffer->queuedRecords)
                {
                    Mem_Free(buffer->queuedRecords);
                    buffer->queuedRecords = nullptr;
                }
                buffer->queuedCount = 0;
                buffer->queuedEmitterCount = 0;
            }
        }
        effects->blocksSpawning = 1;
    }
    if (world->screenDroplets)
        ScreenDroplets_Clear(world->screenDroplets);
    if (world->quadLists)
    {
        for (QuadList* list = world->quadLists->quadLists; list; list = list->next)
        {
            if (list->isSuspended)
                continue;
            if (list->records)
            {
                Mem_Free(list->records);
                list->records = nullptr;
            }
            if (list->vertexBuffer)
            {
                D3DResource_Release(list->vertexBuffer);
                list->vertexBuffer = nullptr;
                list->vertices = nullptr;
            }
            list->isSuspended = 1;
        }
    }

    BundleOwner& bundles = world->bundles;
    if (world->releasesBundles)
    {
        for (const AssetId& id : bundles.specialBundles)
        {
            if (id)
                BundleDatabase_DeactivateById(&id);
        }
    }
    if (world->releasesBundles)
    {
        bool released = BundleOwner_DropTextureMips(&bundles);
        if (!released)
        {
            auto* const avatar = static_cast<Entity*>(world->background);
            if (avatar && next)
            {
                const auto* const model = reinterpret_cast<const ModelInstance*>(avatar->model);
                if (!Movie_SameAsset(next, &model->assetId))
                {
                    ModelInstance_ReleaseStreamedTextures(model);
                    released = true;
                }
            }
        }
        if (released)
            world->textureGrid.texturesReleased = 1;
    }
    if (world->releasesBundles)
        BundleOwner_UnloadSpecialBundles(&bundles);
}

// 0x82392E80. Remakes what World_OnLeaving freed once the world is the active one again.
void World_OnActivated(GameWorld* world)
{
    WorldMessageWorld message{};
    WorldMessage_Init(&message, kObjMsgSceneStackPromotion);
    message.world = world;
    WorldMessages_Post(world, &message);
    World_SendToObjects(world, &message);
    World_PauseSounds(world, false);
    Audio_ResumeWorkspace(world->audioWorkspace);
    g_uiPauseHolds = 0;
    g_previousUiPauseHolds = 0;
    Physics_SetHavokWorldOnThreads(&world->physics.havokWorld);
    if (!world->renderer)
    {
        void* const block = Mem_Alloc(sizeof(WorldRenderer));
        world->renderer = block ? WorldRenderer_Init(static_cast<WorldRenderer*>(block), world) : nullptr;
    }
    if (world->objectHolder->sharedEnvMapFaceIds[0])
        Render_DrawSharedEnvMapFaces(world->objectHolder->sharedEnvMapFaceIds);
    Render_ResetDeviceState();
    World_PrepareForLoad();
    StreamedTextures_ReleaseTops();
    TexturePools_Create(world->texturePoolSize, world->texturePoolBlockCount);

    if (EffectManager* const effects = world->effectManager; effects && effects->blocksSpawning)
    {
        if (auto* const particles = static_cast<ParticleSystem*>(effects->systems[0]))
        {
            for (ParticleSystem::BufferNode* node = particles->firstBuffer; node; node = node->next)
                GpuParticleBuffer_Restart(node->buffer);
        }
        effects->blocksSpawning = 0;
    }
    if (world->quadLists)
    {
        for (QuadList* list = world->quadLists->quadLists; list; list = list->next)
            DecalBatch_RecreateBuffers(list);
    }
    if (world->releasesBundles)
    {
        for (const AssetId& id : world->bundles.specialBundles)
        {
            if (id)
                AssetBundle_Load(nullptr, &id, true, false, false);
        }
    }
    if (world->textureGrid.texturesReleased && world->releasesBundles)
    {
        if (!BundleOwner_RestoreTextureMips(&world->bundles))
        {
            if (auto* const avatar = static_cast<Entity*>(world->background))
                ModelInstance_ReacquireStreamedTextures(reinterpret_cast<const ModelInstance*>(avatar->model));
        }
        world->textureGrid.texturesReleased = 0;
    }
    if (!g_garageBlockSetsLoaded)
        GarageBlockSets_Load();
}

// 0x821E2D58. Drops the stacks' entries whose sound stopped, then in state 1 starts the waiting ones.
void World_UpdateMusic(GameWorld* world)
{
    WorldMusic* const block = world->music;
    const auto prune = [world, block](const int32_t* stack, int32_t depth) {
        for (int32_t i = depth - 1; i >= 0; --i)
        {
            MusicTrack& entry = block->tracks[stack[i]];
            if (!entry.isPlaying || entry.isPaused)
                continue;
            if (!AudioEmitter_IsHandlePlaying(entry.sound) || !WorldMusic_UpdateTrack(world, block, stack[i]))
                block->tracks[stack[i]].isPlaying = 0;
        }
    };
    prune(block->backgroundStack, block->backgroundDepth);
    prune(block->musicStack, block->musicDepth);

    if (world->state != 1)
        return;
    for (int32_t i = 0; i < block->tracksToStartCount; ++i)
    {
        const int32_t index = block->tracksToStart[i];
        MusicTrack& entry = block->tracks[index];
        const uint32_t workspace = entry.playsWhilePaused ? 0 : block->workspace;
        if (entry.zones)
            WorldMusic_UpdateTrackZone(world, block, index);
        else
            entry.sound = Audio_PlayCueHash(&entry.cue, workspace, entry.volume);
        LevelScript_RecordCue(entry.sound, &entry.cue, nullptr, nullptr, workspace, true, nullptr, entry.volume);
        entry.isPlaying = 1;
    }
    block->tracksToStartCount = 0;
}

// 0x823A0410. Steps a playing entry's fade and zone and sets its volume; false once its sound has stopped.
bool WorldMusic_UpdateTrack(GameWorld* world, WorldMusic* block, int32_t index)
{
    float scale = block->backgroundVolume;
    for (int32_t i = 0; i < 6; ++i)
    {
        if (block->musicStack[i] == index)
        {
            scale = block->musicVolume;
            break;
        }
    }

    MusicTrack& entry = block->tracks[index];
    if (!AudioEmitter_IsHandlePlaying(entry.sound))
        return false;
    if (entry.zones)
        WorldMusic_UpdateTrackZone(world, block, index);

    if (entry.volume != entry.fadeEndVolume)
    {
        entry.fadeTimer += g_frameTime;
        entry.volume = (entry.fadeEndVolume - entry.fadeStartVolume) * (entry.fadeTimer / entry.fadeTime) + entry.fadeStartVolume;
        if (entry.fadeTimer >= entry.fadeTime)
            entry.volume = entry.fadeEndVolume;
    }
    Audio_SetSoundVolume(entry.sound, entry.volume * scale);

    const float volume = entry.volume * scale;
    LevelScript* const script = Level_CurrentScript();
    if (script && script->isRecording && !script->isReplay)
    {
        if (ScriptHandle* const handle = ScriptHandles_Find(&script->handles, entry.sound, kScriptHandleCue))
        {
            handle->volumeWasSet = 1;
            if (volume != handle->volume)
            {
                handle->volume = volume;
                handle->volumeChanged = 1;
            }
        }
    }
    return true;
}

// 0x823A0138. Finds the zone the player is in and, once it has lasted 2 seconds, switches to that zone's cue.
// The zone is looked at again 5 seconds after a switch.
void WorldMusic_UpdateTrackZone(GameWorld* world, WorldMusic* block, int32_t index)
{
    constexpr float kZoneHoldTime = 2.0f;
    constexpr float kZoneCheckDelay = 5.0f;
    MusicTrack& entry = block->tracks[index];
    MusicZones* const zone = entry.zones;
    if (zone->checkDelay > 0.0f)
    {
        zone->checkDelay -= WorldFrameTime(world);
        return;
    }

    Entity* player = nullptr;
    for (WorldActorEntry* it = world->actors; it < world->actorsEnd; ++it)
    {
        Entity* const candidate = reinterpret_cast<Entity*>(it->actor);
        if (Entity_PassesQueryFlags(nullptr, candidate, 0x2000))
        {
            player = candidate;
            break;
        }
    }
    if (!player)
        return;

    const Vec4 position = player->position;
    uint32_t id = 0;
    switch (zone->zoneSource)
    {
    case 0:
    {
        bool keep = false;
        if (zone->zoneId)
        {
            const LevelShape* shape = nullptr;
            for (const LevelShape* it = world->levelShapes.begin; it < world->levelShapes.end; ++it)
            {
                if (it->id == zone->zoneId)
                {
                    shape = it;
                    break;
                }
            }
            keep = !shape || LevelShape_ContainsPointXZ(shape, &position);
        }
        if (keep && zone->zoneId)
        {
            id = zone->zoneId;
            break;
        }
        if (const LevelShape* const shape = LevelShapes_FindByFlagsContainingPoint(&world->levelShapes, &position, 0x200, 0))
            id = shape->id;
        break;
    }
    case 1:
        id = player->area ? player->area->areaId : 1;
        break;
    case 2:
        id = player->camera ? ((player->camera->camera.flags & 0xA0) ? 2 : 1) : 1;
        break;
    default:
        break;
    }

    if (id != zone->zoneId && zone->changeDelay > 0.0f)
    {
        zone->changeDelay -= WorldFrameTime(world);
        return;
    }
    zone->changeDelay = kZoneHoldTime;
    zone->zoneId = id;

    int32_t cue = 0;
    if (zone->zoneId)
    {
        for (int32_t i = 0; i < zone->cueCount; ++i)
        {
            if (zone->cues[i].zoneId == zone->zoneId)
            {
                cue = i;
                break;
            }
        }
    }
    if (cue == zone->playingIndex)
        return;
    entry.cue = zone->cues[cue].cue;
    entry.sound = Audio_PlayCueHash(&entry.cue, block->workspace, entry.volume);
    LevelScript_RecordCue(entry.sound, &entry.cue, nullptr, nullptr, block->workspace, true, nullptr, entry.volume);
    zone->playingIndex = cue;
    zone->checkDelay = kZoneCheckDelay;
}

namespace
{
// The first entry of the block not taken, or -1.
int32_t FreeMusicEntry(const WorldMusic* block)
{
    for (int32_t i = 0; i < 12; ++i)
    {
        if (!block->tracks[i].isTaken)
            return i;
    }
    return -1;
}
} // namespace

// 0x823A0568. Ducks the entries of the stacks asked for, and marks the entry at index as ducking them.
void WorldMusic_DuckStacks(WorldMusic* block, bool duckA, bool duckB, int32_t index)
{
    if (duckA)
    {
        for (int32_t i = 0; i < block->backgroundDepth; ++i)
        {
            MusicTrack& entry = block->tracks[block->backgroundStack[i]];
            if (!entry.duckCount)
            {
                entry.unduckedVolume = entry.volume;
                entry.fadeStartVolume = entry.volume;
                entry.fadeTime = 1.0f;
                entry.fadeEndVolume = 0.0f;
                entry.fadeTimer = g_frameTime;
            }
            ++entry.duckCount;
        }
    }
    block->tracks[index].ducksBackground = duckA ? 1 : 0;

    if (duckB)
    {
        for (int32_t i = 0; i < block->musicDepth; ++i)
        {
            MusicTrack& entry = block->tracks[block->musicStack[i]];
            if (!entry.duckCount)
            {
                if (!(entry.fadeTime > entry.fadeTimer))
                    entry.unduckedVolume = entry.volume;
                entry.fadeTime = 1.0f;
                entry.fadeEndVolume = 0.0f;
                entry.fadeStartVolume = entry.volume;
                entry.fadeTimer = g_frameTime;
            }
            ++entry.duckCount;
        }
    }
    block->tracks[index].ducksMusic = duckB ? 1 : 0;
}

// 0x823A0708. Takes a duck off the entries of the stacks asked for; those no longer ducked fade back.
void WorldMusic_UnduckStacks(WorldMusic* block, bool a, bool b)
{
    const auto unduck = [block](const int32_t* stack, int32_t depth) {
        for (int32_t i = 0; i < depth; ++i)
        {
            MusicTrack& entry = block->tracks[stack[i]];
            if (entry.duckCount > 0 && --entry.duckCount == 0)
            {
                entry.fadeTime = 1.0f;
                entry.fadeEndVolume = entry.unduckedVolume;
                entry.fadeStartVolume = entry.volume;
                entry.fadeTimer = g_frameTime;
            }
        }
    };
    if (a)
        unduck(block->backgroundStack, block->backgroundDepth);
    if (b)
        unduck(block->musicStack, block->musicDepth);
}

// 0x823A0040. Stops the top entry of a stack, frees it and lifts its ducks; returns -1.
// The Xbox passes only the stack and reads its depth just after it.
int32_t WorldMusic_PopTrack(WorldMusic* block, int32_t* stack, int32_t* depth)
{
    MusicTrack& top = block->tracks[stack[*depth - 1]];
    const bool a = top.ducksBackground != 0;
    const bool b = top.ducksMusic != 0;
    LevelScript_ReleaseHandle(top.sound);
    Audio_StopCue(top.sound, 0);

    const int32_t index = stack[*depth - 1];
    stack[*depth - 1] = -1;
    --*depth;
    MusicTrack& entry = block->tracks[index];
    entry.volume = 1.0f;
    entry.fadeStartVolume = 1.0f;
    entry.fadeEndVolume = 1.0f;
    entry.fadeTime = 0.0f;
    entry.cue = 0;
    entry.sound = nullptr;
    entry.isTaken = 0;
    entry.ducksBackground = 0;
    entry.ducksMusic = 0;
    entry.duckCount = 0;
    entry.isPaused = 0;
    entry.isPlaying = 0;
    entry.playsWhilePaused = 0;
    if (entry.zones)
    {
        Mem_Free(entry.zones);
        entry.zones = nullptr;
    }
    WorldMusic_UnduckStacks(block, a, b);
    return -1;
}

// 0x821ECEB8. Pushes a cue on musicStack and queues it to start; the top is reused when it plays the
// same cue. The Xbox's r5 slot is the volume's and is otherwise unused.
int32_t WorldMusic_PushMusic(WorldMusic* block, const uint32_t* cue, float volume, uint8_t duckA)
{
    if (block->musicDepth > 0)
    {
        const int32_t top = block->musicStack[block->musicDepth - 1];
        if (top != -1 && Audio_IsSameCue(*cue, block->tracks[top].cue))
        {
            block->tracks[top].cue = *cue;
            block->tracksToStart[block->tracksToStartCount++] = top;
            return top;
        }
    }

    const int32_t index = FreeMusicEntry(block);
    if (index != -1)
    {
        MusicTrack& entry = block->tracks[index];
        entry.volume = volume;
        entry.fadeStartVolume = volume;
        entry.fadeEndVolume = volume;
        entry.cue = *cue;
        entry.isTaken = 1;
    }
    block->tracksToStart[block->tracksToStartCount++] = index;
    WorldMusic_DuckStacks(block, duckA != 0, true, index);
    block->musicStack[block->musicDepth++] = index;
    MusicTrack& entry = block->tracks[index];
    entry.ducksBackground = duckA;
    entry.ducksMusic = 1;
    entry.zones = nullptr;
    return index;
}

// 0x8239FF98. Pushes a cue on backgroundStack and queues it to start; it ducks nothing.
int32_t WorldMusic_PushBackground(WorldMusic* block, const uint32_t* cue, float volume)
{
    const int32_t index = FreeMusicEntry(block);
    if (index != -1)
    {
        MusicTrack& entry = block->tracks[index];
        entry.fadeEndVolume = volume;
        entry.volume = volume;
        entry.fadeStartVolume = volume;
        entry.cue = *cue;
        entry.isTaken = 1;
    }
    MusicTrack& entry = block->tracks[index];
    entry.ducksBackground = 0;
    entry.ducksMusic = 0;
    block->backgroundStack[block->backgroundDepth++] = index;
    block->tracksToStart[block->tracksToStartCount++] = index;
    return index;
}

// 0x823A0870. Adds a zone's cue to the top musicStack entry, first pushing a zoned entry when the top has no zones.
void WorldMusic_AddZoneCue(WorldMusic* block, const uint32_t* cue, uint32_t zoneId,
                                uint32_t source)
{
    constexpr int32_t kZoneCapacity = 6;
    MusicZones* zones =
        block->musicDepth > 0 ? block->tracks[block->musicStack[block->musicDepth - 1]].zones : nullptr;
    if (!zones)
    {
        const int32_t index = WorldMusic_PushMusic(block, cue, 1.0f, 0);
        zones = static_cast<MusicZones*>(
            Mem_AllocZeroed(offsetof(MusicZones, cues) +
                            kZoneCapacity * sizeof(MusicZoneCue)));
        block->tracks[index].zones = zones;
        zones->playingIndex = -1;
        zones->zoneId = 0;
        zones->zoneSource = source;
        zones->changeDelay = 0.0f;
    }
    zones->cues[zones->cueCount].zoneId = zoneId;
    zones->cues[zones->cueCount].cue = *cue;
    ++zones->cueCount;
}

// 0x82392610. Takes the oldest queued state off and enters it, leaving the current state first.
void World_EnterQueuedState(GameWorld* world, int32_t state)
{
    const int32_t previous = world->state;
    --world->queuedStateCount;
    if (previous == state)
        return;

    if (previous == 0 || previous == 3)
    {
        World_PauseSounds(world, false);
    }
    else if (previous == 2)
    {
        if (g_isWorldLoading)
        {
            g_isWorldLoading = 0;
            --g_pauseBlockCount;
        }
        if (g_systemUIState == 1)
            SystemUI_SetState(1);
        if (g_gameMode == 2 && g_gameplayState != 2 && g_canPauseGameplay && !g_pauseBlockCount)
        {
            Hooks_Call(40, 0);
            Gameplay_Pause();
        }
        Hooks_Call(14, 0);
    }

    if (g_worldHooks.onStateChange)
        g_worldHooks.onStateChange(world, state);
    switch (state)
    {
    case 0:
    {
        // Leaving state 1 only pauses when another state but 1 is still queued.
        const int32_t depth = world->queuedStateCount;
        if (previous != 1 || (depth > 0 && depth < 4 && world->queuedStates[depth - 1] != 1))
            World_PauseSounds(world, true);
        break;
    }
    case 2:
        world->isLoading = 1;
        if (!g_isWorldLoading)
        {
            g_isWorldLoading = 1;
            ++g_pauseBlockCount;
        }
        world->unk48 = 4;
        WorldSetup_BeginLoad(&world->setup, world);
        break;
    case 3:
        World_PauseSounds(world, true);
        break;
    default:
        break;
    }
    world->state = state;
}

// 0x82268F78. Enters the queued states, then runs the current one: 1 ticks, 2 finishes the load, 4 goes to 1.
void World_StepState(GameWorld* world)
{
    world->stepStartState = world->state;
    if (world->queuedStateCount && !world->isLoading && !world->holdsQueuedStates)
    {
        const int32_t* next = world->queuedStates;
        do
            World_EnterQueuedState(world, *next++);
        while (world->queuedStateCount);
    }
    if (g_worldHooks.onStateStep)
        g_worldHooks.onStateStep(world);
    World_UpdateMovie(world);

    switch (world->state)
    {
    case 0:
    case 3:
        if (g_worldHooks.onStoppedStep)
            g_worldHooks.onStoppedStep(world);
        break;
    case 1:
        World_StepPlaying(world);
        break;
    case 2:
    {
        if (world->hasLoaded)
            break;
        if (world->physics.isActive)
            WorldPhysics_FinishStep(&world->physics, world);
        const bool ready =
            !g_isOnline || (g_lobby && LobbyNetObject_GetLoadState(g_lobby) == 4);
        if (ready)
        {
            g_environmentConstants.lightBoxes = 0;
            g_environmentConstants.otherWaterFogColor = Vec4{1.0f, 0.0f, 0.0f, 1.0f};
            world->isLoading = 0;
            WorldSetup_FinishLoad(&world->setup, world);
            WorldScriptRequests_Update(&world->scriptRequests);
            Level_FinishLoad(world->stateAfterLoad, true);
            world->hasLoaded = 1;
        }
        WorldPhysics_SplitIslands(&world->physics);
        const int32_t rate = g_fiftyHzVideo && !g_forceSixtyHz ? 25 : 30;
        WorldPhysics_StartStep(&world->physics, world, 1.0f / static_cast<float>(rate) * world->clock.timeScale);
        break;
    }
    case 4:
        World_FreeLeavingObjects(world, false);
        Hooks_Call(10, reinterpret_cast<intptr_t>(world));
        World_PushState(world, 1);
        break;
    default:
        break;
    }
}

// 0x8226B848, given world+0x508 on the Xbox. Moves each waiting 0x510 object to the front of the 0x508 list and the
// end of the 0x520 list, then tells it which world it is in.
void World_InsertArrivingSceneObjects(GameWorld* world, GameWorld* insertWorld)
{
    if (!world->arrivingSceneObjects.next)
        return;
    WorldMessageWorld message{};
    WorldMessage_Init(&message, kObjMsgSceneControlSceneInsert);
    message.world = insertWorld;
    while (WorldLink* link = world->arrivingSceneObjects.next)
    {
        SceneListObject* object = SceneListObject::FromLink(link);
        UnlinkWorldLink(link);
        WorldLink* head = &world->sceneObjects;
        while (head->prev)
            head = head->prev;
        PushWorldLink(head, link);

        WorldLink* last = &world->steppedSceneObjects;
        while (last->next)
            last = last->next;
        last->next = &object->updateLink;
        object->updateLink.next = nullptr;
        object->updateLink.prev = last;
        object->HandleMessage(&message);
    }
}

// 0x82268DD0, given world+0x7F8 on the Xbox. Inserts each object waiting on the 0x8D4 list into objectsWorld's scene,
// adds it to the 0x7FC and 0x888 arrays and announces it.
void World_InsertArrivingObjects(GameWorld* world)
{
    if (!world->arrivingObjects.next)
        return;
    GameWorld* scene = world->objectsWorld;
    WorldMessageAvatarInserted inserted{};
    WorldMessage_Init(&inserted, kObjMsgSceneAvatarInserted);
    inserted.world = scene;
    WorldMessageWorld insert{};
    WorldMessage_Init(&insert, kObjMsgAvatarSceneInsert);
    insert.world = scene;
    const bool pump = LoadingScreen_ShouldPump();
    while (WorldLink* link = world->arrivingObjects.next)
    {
        WorldEntityObject* object = WorldEntityObject::FromLink(link);
        if (pump)
            LoadingScreen_KeepAlive();
        object->sceneState = 1;
        object->HandleMessage(&insert);
        object->sceneState = 2;
        UnlinkWorldLink(link);
        auto* entry = static_cast<WorldObjectEntry*>(InlineArray_Push(&world->objects));
        entry->object = object;
        entry->type = object->tag;
        *static_cast<WorldEntityObject**>(InlineArray_Push(&world->updatedObjects)) = object;

        inserted.object = object;
        object->HandleMessage(&inserted);
        bool post = true;
        if (object->elementId || (object->stateFlags & 8))
        {
            post = object->typeBits != 0;
        }
        else
        {
            for (WorldObjectEntry* other = InlineArray_Begin<WorldObjectEntry>(scene->objects);
                 other < InlineArray_End<WorldObjectEntry>(scene->objects); ++other)
            {
                if (other->object != object)
                    other->object->HandleMessage(&inserted);
            }
        }
        if (post)
            WorldMessages_Post(scene, &inserted);
        if (object->stateFlags & 1)
            WorldObjectHolder_SendMessage(scene->objectHolder, &inserted);
    }
}

// 0x822309B8. Steps one world: its job on queue 5 runs alongside the state's own work.
void World_Update(GameWorld* world)
{
    const float frameTime = world->state == 1 ? WorldFrameTime(world) : 0.0f;
    if (world->physics.isActive)
        WorldPhysics_FinishStep(&world->physics, world);

    world->navigation.queriesDone = 0;
    world->navigation.stopRequested = 0;
    PostWorldJob(world);
    if (g_worldHooks.onUpdateStart)
        g_worldHooks.onUpdateStart(world);

    const uint32_t state = static_cast<uint32_t>(world->state);
    if (state == 0)
        UpdateEnclosedAreas(world);
    else if (state == 1)
        UpdatePlaying(world);

    if (g_worldHooks.onUpdateEnd)
        g_worldHooks.onUpdateEnd(world);
    Job_Post(kJobRequestStop, kWorldJobQueue, reinterpret_cast<uintptr_t>(&world->navigation));
    while (!world->navigation.queriesDone)
        JobWorker_Loop();

    World_InsertArrivingSceneObjects(world, world);
    World_InsertArrivingObjects(world);
    UpdateSceneObjects(world);
    if (world->state == 1)
        ParticleManager_UpdateModelEmitters(&world->particles);

    WorldMessageObject removed;
    WorldMessage_Init(&removed, kObjMsgSceneControllerRemoved);
    for (WorldLink* link = world->sceneObjectsToDestroy.next; link;)
    {
        SceneControlObj* object = SceneControlObj::FromDestroyLink(link);
        link = link->next;
        removed.object = object;
        World_SendToObjects(world, &removed);
        WorldMessages_Post(world, &removed);
        Object_DestroyAndFree(object);
    }
    World_FreeLeavingObjects(world, false);
    DrainAudioEvents(world);

    WorldPhysics_StartStep(&world->physics, world, frameTime);
    if (world->state != 2)
        WorldTextureStreaming_Update(&world->textureGrid);
    if (world->state == 1)
    {
        Hooks_Call(16, reinterpret_cast<intptr_t>(world));
        ParticleManager_UpdateModellessEmitters(&world->particles);
    }
    else if (world->state == 5)
    {
        Hooks_Call(16, reinterpret_cast<intptr_t>(world));
    }
    for (WorldLink* node = world->audioPaths.next; node; node = node->next)
        meTickPath(&world->audioWorkspace, static_cast<WorldAudioPath*>(node));
    World_UpdateMusic(world);
    UpdateEnvironmentTimer(world->environment, frameTime);

    if (world->state == 1)
    {
        const float clockTime = WorldFrameTime(world);
        WorldClock& clock = world->clock;
        clock.replayTime += clockTime;
        clock.time += clockTime;
        clock.renderTime += clockTime;
        clock.lastFrame = ++clock.frameCount;
    }
    // The Xbox then searches the slots for this world as the active one and discards the result.
}

// 0x82202B58. Deletes retired objects whose count runs out, then steps the buckets and the pending list.
void WorldObjects_Update(WorldObjects* objects, float frameTime, int32_t index)
{
    for (WorldLink* link = objects->retired.next; link;)
    {
        WorldObject* object = WorldObject::FromLink(link);
        bool expired = false;
        if (object->framesUntilDelete > 0)
        {
            if (object->framesUntilDelete == 1)
                expired = true;
            else
                --object->framesUntilDelete;
        }
        link = link->next;
        if (expired)
            delete object;
    }

    for (WorldLink& bucket : objects->buckets)
    {
        for (WorldLink* link = bucket.next; link;)
        {
            WorldObject* object = WorldObject::FromLink(link);
            const int32_t retired = object->Update(frameTime, index);
            object->isStepped[index] = 1;
            link = link->next;
            if (retired)
            {
                UnlinkWorldLink(&object->link);
                PushWorldLink(&objects->retired, &object->link);
                object->framesUntilDelete = 3;
            }
        }
    }

    for (WorldLink* link = objects->pending.next; link;)
    {
        WorldObject* object = WorldObject::FromLink(link);
        const int32_t retired = object->Update(frameTime, index);
        object->isStepped[index] = 1;
        link = link->next;
        UnlinkWorldLink(&object->link);
        if (retired)
        {
            PushWorldLink(&objects->retired, &object->link);
            object->framesUntilDelete = 3;
        }
        else
        {
            PushWorldLink(&objects->buckets[object->bucket], &object->link);
        }
    }
}

// 0x8238F240. Sets isOn of the lights whose lightId is the id, marking them changed; a change is recorded with
// event 49 by the environment's world's level script, or the current one.
void WorldEnvironment_SwitchLights(WorldEnvironment* environment, int32_t id, int32_t value)
{
    constexpr int32_t kEvent = 49;
    for (int32_t i = 0; i < environment->lightCount; ++i)
    {
        WorldEnvironmentLight& light = environment->lights[i];
        if (light.lightId != id)
            continue;
        if (light.isOn != value)
        {
            GameWorld* const world =
                environment->world ? environment->world : (g_currentWorldSlot ? g_currentWorldSlot->world : nullptr);
            LevelScript* script = world && world->level ? &world->level->script : nullptr;
            if (!script)
                script = Level_CurrentScript();
            if (script && script->isRecording && !script->isReplay)
            {
                const int32_t event[2] = {id, value};
                script->recorder->RecordEvent(script, kEvent, event);
            }
        }
        light.isOn = value;
        light.hasChanged = 1;
    }
}

// 0x8238F180. Frees the handle's entry, moving the last entry into its place, and its slot in lightBoxes's block.
void FxGravityGun_RemoveEntry(WorldEnvironment* environment, int32_t handle)
{
    const int32_t entry = environment->lightOfHandle[handle];
    const int32_t last = --environment->lightCount;
    if (entry != last)
        environment->lights[entry] = environment->lights[last];
    int32_t moved = 0;
    while (environment->lightOfHandle[moved] != environment->lightCount)
        ++moved;
    environment->lightOfHandle[moved] = entry;
    const int32_t slot = environment->boxOfHandle[handle];
    environment->lightOfHandle[handle] = environment->lightCount;
    if (slot >= 0)
        SortedBoxes_Remove(environment->lightBoxes->boxes, slot);
}

// 0x822EDD88
SortedBoxes* ParticlePool_Init(SortedBoxes* pool)
{
    constexpr int32_t kSlots = 1280;
    pool->unk01[0] = 0;
    pool->needsSorting = 1;
    pool->capacity = kSlots;
    pool->usedCount = 0;
    pool->boxes = nullptr;
    pool->unk10 = nullptr;
    pool->pairCapacity = 1024;
    pool->pairCount = 0;
    pool->pairs = nullptr;
    for (int axis = 0; axis < 3; ++axis)
    {
        pool->ends[axis] = nullptr;
        pool->endIndices[axis] = nullptr;
    }
    pool->lowestFreeSlot = 0;
    pool->slotsEnd = 0;
    pool->boxes = static_cast<SortedBox*>(Mem_Alloc(sizeof(SortedBox) * kSlots));
    std::memset(pool->boxes, 0, sizeof(SortedBox) * static_cast<uint32_t>(pool->capacity));
    pool->unk10 = static_cast<uint32_t*>(Mem_Alloc(sizeof(uint32_t) * static_cast<uint32_t>(pool->capacity)));
    pool->pairs = static_cast<uint64_t*>(Mem_Alloc(sizeof(uint64_t) * static_cast<uint32_t>(pool->pairCapacity)));
    for (SortedBoxEnd*& ends : pool->ends)
        ends = static_cast<SortedBoxEnd*>(
            Mem_Alloc(sizeof(SortedBoxEnd) * 2 * static_cast<uint32_t>(pool->capacity)));
    for (uint32_t*& ends : pool->endIndices)
        ends = static_cast<uint32_t*>(Mem_Alloc(sizeof(uint32_t) * 2 * static_cast<uint32_t>(pool->capacity)));
    return pool;
}

// 0x82219598. Frees the pool's arrays, then the pool.
void SortedBoxes_Destroy(SortedBoxes* pool)
{
    for (void* block : {static_cast<void*>(pool->boxes), static_cast<void*>(pool->unk10),
                        static_cast<void*>(pool->pairs), static_cast<void*>(pool->ends[0]),
                        static_cast<void*>(pool->ends[1]), static_cast<void*>(pool->ends[2]),
                        static_cast<void*>(pool->endIndices[0]), static_cast<void*>(pool->endIndices[1]),
                        static_cast<void*>(pool->endIndices[2])})
    {
        if (block)
            Mem_Free(block);
    }
    Mem_Free(pool);
}

namespace
{
// The XMLoadColor of a 0xRRGGBBAA colour.
Vec4 LoadColour(uint32_t colour)
{
    Vec4 loaded;
    Color_UnpackArgb(colour, &loaded.x);
    return loaded;
}

// XMVector3Normalize: all four lanes scaled, or zero for a zero length.
Vec4 Normalize3(const Vec4& v)
{
    const float lengthSquared = v.x * v.x + v.y * v.y + v.z * v.z;
    if (lengthSquared == 0.0f)
        return Vec4{};
    const float scale = 1.0f / std::sqrt(lengthSquared);
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}
} // namespace

// 0x8238ED50. The defaults come from unk_82D99320, which nothing else reads. The Xbox's base for both directions
// is a leftover vector register, taken as zero.
void WorldEnvironment_InitLights(WorldEnvironment* environment)
{
    constexpr float kDegrees = 0.017453292f; // flt_820FF5C0
    for (WorldEnvironmentRecord& record : environment->records)
    {
        record.ambientColor = LoadColour(0x6E6E6E00);
        record.lightColor = LoadColour(0xFFFFFF00);
        record.lightDirection = Normalize3(Vector3_MoveAlongAngles(Vec4{}, 44.75f * kDegrees, 90.0f * kDegrees, 1.0f));
        record.lightIntensity = 1.0f;
        record.secondLightIntensity = 0.0f;
        record.intensity = 1.0f;
        record.alternateAmbientColor = LoadColour(0x6E6E6E00);
        record.secondLightColor = LoadColour(0);
        record.secondLightDirection = Normalize3(Vector3_MoveAlongAngles(Vec4{}, 44.75f * kDegrees, 268.0f * kDegrees, 1.0f));
        record.secondLightColor = Vec4{record.secondLightColor.x * 0.0f, record.secondLightColor.y * 0.0f, record.secondLightColor.z * 0.0f, record.secondLightColor.w * 0.0f};
        record.fogColor = LoadColour(0xFFFFFF00);
        record.fogAmount = 0.7f;
        record.fogStart = 400.0f;
        record.fogEnd = 1500.0f;
        std::memcpy(&record.unk130, &record.unk70, 0x60);
        record.bloomValues[0] = 0.02f;
        record.bloomValues[1] = 1.3f;
        record.bloomValues[2] = 1.0f;
        record.bloomValues[3] = 2.0f;
        record.bloomValues[4] = 0.4f;
        record.bloomTint = 1.0f;
    }
    for (int32_t i = 0; i < 80; ++i)
    {
        environment->lights[i].hasChanged = 1;
        environment->lightOfHandle[i] = i;
    }
}

// 0x822EDF50. Clears the slot and lowers the block's counts.
void SortedBoxes_Remove(SortedBoxes* block, int32_t index)
{
    SortedBox& entry = block->boxes[index];
    entry.lowCorner = {}; // v45 | v77 on the Xbox, taken as zero
    entry.highCorner = {};
    entry.userValues[0] = entry.userValues[1] = entry.userValues[2] = entry.userValues[3] = 0;
    entry.isUsed = 0;
    if (block->lowestFreeSlot >= index)
        block->lowestFreeSlot = index;
    if (block->usedCount-- == 1)
        block->slotsEnd = 0;
    else if (index == block->slotsEnd - 1)
    {
        do
            --block->slotsEnd;
        while (!block->boxes[block->slotsEnd - 1].isUsed);
    }
    block->pairCount = 0;
    block->needsSorting = 1;
}

namespace
{
Vec4 BoxMin(const Vec4& center, float radius)
{
    return Vec4{center.x - radius, center.y - radius, center.z - radius, center.w - radius};
}

Vec4 BoxMax(const Vec4& center, float radius)
{
    return Vec4{center.x + radius, center.y + radius, center.z + radius, center.w + radius};
}
} // namespace

// 0x823533A0. Takes the first free slot from lowestFreeSlot on; the box's ends get sorted in later.
int32_t SortedBoxes_Add(SortedBoxes* block, const Vec4& center, int32_t kind, int32_t pairMask, int32_t handle,
                             float radius)
{
    if (block->usedCount == block->capacity)
        return -1;
    int32_t slot = block->lowestFreeSlot;
    while (slot < block->capacity && block->boxes[slot].isUsed)
        ++slot;
    if (slot >= block->capacity)
        return -1;
    SortedBox& entry = block->boxes[slot];
    entry.lowCorner = BoxMin(center, radius);
    entry.highCorner = BoxMax(center, radius);
    entry.userValues[1] = kind;
    entry.userValues[0] = 0;
    entry.userValues[2] = pairMask;
    entry.userValues[3] = handle;
    entry.isUsed = 1;
    block->pairCount = 0;
    block->lowestFreeSlot = slot + 1;
    ++block->usedCount;
    if (block->slotsEnd < slot + 1)
        block->slotsEnd = slot + 1;
    block->needsSorting = 1;
    return slot;
}

// 0x823534C0. Moves the slot's box; while the ends are sorted, their places on each axis follow.
void SortedBoxes_Move(SortedBoxes* block, int32_t slot, const Vec4& center, float radius)
{
    const Vec4 min = BoxMin(center, radius);
    const Vec4 max = BoxMax(center, radius);
    block->boxes[slot].lowCorner = min;
    block->boxes[slot].highCorner = max;
    if (block->needsSorting)
        return;
    const float mins[3] = {min.x, min.y, min.z};
    const float maxs[3] = {max.x, max.y, max.z};
    for (int axis = 0; axis < 3; ++axis)
        block->ends[axis][block->endIndices[axis][slot * 2]].position = mins[axis];
    for (int axis = 0; axis < 3; ++axis)
        block->ends[axis][block->endIndices[axis][slot * 2 + 1]].position = maxs[axis];
}

// 0x8238EFD8. Fills the next entry with a plain light pointing down, and gives it a free handle and a box.
int32_t FxGravityGun_AddEntry(WorldEnvironment* environment, const Vec4* position, const Vec4* color, float innerRadius,
                               float radius, int32_t lightId)
{
    constexpr int32_t kMaxLights = 80;
    constexpr float kNoCone = -2.0f;                       // flt_821029EC
    constexpr Vec4 kDown{0.0f, -1.0f, 0.0f, 0.0f};        // v69
    if (environment->lightCount >= kMaxLights)
        return -1;
    WorldEnvironmentLight& light = environment->lights[environment->lightCount];
    light.position = *position;
    light.color = *color;
    light.innerRadius = innerRadius;
    light.radius = radius;
    light.localPosition = *position;
    light.bone = -1;
    light.firstColor = *color;
    light.lightId = lightId;
    light.isOn = lightId == 0;
    light.coneCosine = kNoCone;
    light.direction = kDown;
    light.localDirection = light.direction;
    light.changeMode = 0;
    light.hasChanged = 1;
    int32_t handle = 0;
    while (environment->lightOfHandle[handle] != environment->lightCount)
        ++handle;
    ++environment->lightCount;
    environment->boxOfHandle[handle] =
        SortedBoxes_Add(environment->lightBoxes->boxes, *position, 1, 0, handle, radius);
    return handle;
}

namespace
{
float LightRandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
}

// Whether x, y and z are each within the bound of zero, as vcmpbfp tests them.
bool WithinBound(const Vec4& a, const Vec4& b, float bound)
{
    const float d[3] = {a.x - b.x, a.y - b.y, a.z - b.z};
    for (const float v : d)
    {
        if (!(v >= -bound && v <= bound))
            return false;
    }
    return true;
}

Vec4 Lerp(const Vec4& from, const Vec4& to, float t)
{
    return Vec4{(to.x - from.x) * t + from.x, (to.y - from.y) * t + from.y, (to.z - from.z) * t + from.z,
                (to.w - from.w) * t + from.w};
}
} // namespace

// 0x821C1E38. A light that follows a bone is placed by the bone's frame when the instance's bone slot has one.
void WorldEnvironment_UpdateLight(WorldEnvironment* environment, int32_t handle, const Matrix44& transform, ModelInstance* instance)
{
    constexpr float kMoveBound = 0.001f;  // 0x820FEFEC
    constexpr float kTwoPi = 6.28318548f; // flt_8210987C
    constexpr int32_t kBlink = 1;
    constexpr int32_t kPulse = 2;
    constexpr int32_t kFlicker = 3;
    WorldEnvironmentLight& light = environment->lights[environment->lightOfHandle[handle]];
    Matrix44 frame = transform;
    if (light.bone != -1)
    {
        const auto* const bones =
            static_cast<const EntityBones*>(instance->boneSlots[environment->world->frameIndex]);
        if (bones)
        {
            const SkeletonBone* const bone = ModelInstance_GetSkeletonBone(reinterpret_cast<void**>(instance), light.bone);
            SkeletonBone_GetWorldFrame(&frame, bones, transform, bone, static_cast<uint16_t>(light.bone));
        }
    }
    const Vec4& p = light.localPosition;
    const Vec4& d = light.localDirection;
    const Vec4* const r = frame.r;
    const Vec4 position{p.x * r[0].x + p.y * r[1].x + p.z * r[2].x + r[3].x,
                        p.x * r[0].y + p.y * r[1].y + p.z * r[2].y + r[3].y,
                        p.x * r[0].z + p.y * r[1].z + p.z * r[2].z + r[3].z,
                        p.x * r[0].w + p.y * r[1].w + p.z * r[2].w + r[3].w};
    const Vec4 direction{d.x * r[0].x + d.y * r[1].x + d.z * r[2].x, d.x * r[0].y + d.y * r[1].y + d.z * r[2].y,
                         d.x * r[0].z + d.y * r[1].z + d.z * r[2].z, d.x * r[0].w + d.y * r[1].w + d.z * r[2].w};
    const Vec4 oldPosition = light.position;
    const Vec4 oldDirection = light.direction;
    light.position = position;
    light.direction = direction;
    if (!WithinBound(oldPosition, position, kMoveBound) || !WithinBound(oldDirection, direction, kMoveBound))
        light.hasChanged = 1;
    const int32_t slot = environment->boxOfHandle[handle];
    if (slot >= 0)
        SortedBoxes_Move(environment->lightBoxes->boxes, slot, position, light.radius);
    const int32_t mode = light.changeMode;
    if (!mode)
        return;
    light.hasChanged = 1;
    light.changeProgress += WorldFrameTime(environment->world) / light.changeTime;
    if (light.changeProgress >= 1.0f)
        light.changeProgress = 0.0f;
    if (mode == kBlink)
        light.color = light.changeProgress < 0.5f ? light.firstColor : light.secondColor;
    else if (mode == kPulse)
        light.color = Lerp(light.secondColor, light.firstColor, (Math_PolynomialCos(light.changeProgress * kTwoPi) + 1.0f) * 0.5f);
    else if (mode == kFlicker)
        light.color = Lerp(light.firstColor, light.secondColor, LightRandomUnit());
}

namespace
{
// A record's three 0x60-byte fog blocks: 0x70 blends from, 0xD0 blends to and 0x130 is the one in use.
void CopyFogBlock(void* to, const void* from)
{
    std::memcpy(to, from, 0x60);
}
} // namespace

// 0x8238F378. Blends the record's 0x130 block from 0x70 to 0xD0 by fogBlendTimer over fogBlendTime (backwards at mode
// 2), and settles it once done; mode 1 keeps the 0xD0 block unless fogBlendBackTime is positive.
void WorldEnvironment_UpdateBlend(WorldEnvironment* environment)
{
    WorldEnvironmentRecord& record = environment->records[environment->recordIndex];
    const int32_t mode = record.fogBlendMode;
    if (!mode)
    {
        CopyFogBlock(&record.unk130, &record.unk70);
        return;
    }
    if (record.fogBlendTimer >= record.fogBlendTime)
    {
        if (mode == 1)
        {
            CopyFogBlock(&record.unk130, &record.unkD0);
            if (record.fogBlendBackTime > 0.0f)
                return;
            CopyFogBlock(&record.unk70, &record.unkD0);
        }
        else
        {
            CopyFogBlock(&record.unk130, &record.unk70);
        }
        record.fogBlendTime = 0.0f;
        record.fogBlendMode = 0;
        return;
    }
    float t = record.fogBlendTimer / record.fogBlendTime;
    if (mode == 2)
        t = 1.0f - t;
    const float s = 1.0f - t;
    record.blendedFogColor = Lerp(record.fogColor, record.targetFogColor, t);
    record.blendedWaterFogColor = Lerp(record.waterFogColor, record.targetWaterFogColor, t);
    record.blendedWaterEffectColor = Lerp(record.waterEffectColor, record.targetWaterEffectColor, t);
    record.blendedFogStart = record.targetFogStart * t + record.fogStart * s;
    record.blendedFogEnd = record.targetFogEnd * t + record.fogEnd * s;
    record.blendedFogAmount = record.targetFogAmount * t + record.fogAmount * s;
    record.blendedDesaturateStart = record.targetDesaturateStart * t + record.desaturateStart * s;
    record.blendedDesaturateEnd = record.targetDesaturateEnd * t + record.desaturateEnd * s;
    record.blendedDesaturation = record.desaturation * s + record.targetDesaturation * t;
    for (int i = 0; i < 4; ++i)
        record.blendedWaterFogValues[i] = record.targetWaterFogValues[i] * t + record.waterFogValues[i] * s;
    // The Xbox truncates the to block's 0xDC float into the int at 0x130.
    record.unk130 = static_cast<int32_t>(record.targetDesaturation);
}

// 0x8226B1E8. Makes record 1 from record 0 with the colours, the light direction from the angles and the floats, then
// switches to it and posts objMsgId_Scene_LightingUpdated. The world in r9 isn't read.
void WorldEnvironment_OverrideLighting(WorldEnvironment* environment, uint32_t color0, uint32_t color1, const float* angles,
                   uint32_t color2, GameWorld*, uint32_t color3, float f1, float f2, float f3, float f4,
                   float f5, float f6, float f7, float f8, float f9, float f10, float f11, float f12, float f13)
{
    // The Xbox's base is v45 | v77, taken as zero as elsewhere; it makes the same direction twice.
    const Vec4 direction = Vector3_MoveAlongAngles(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, angles[0], angles[1], 1.0f);
    WorldEnvironmentRecord& record = environment->records[1];
    record = environment->records[0];
    record.lightIntensity = f1;
    record.secondLightIntensity = f2;
    record.fogStart = f3;
    record.fogEnd = f4;
    record.fogAmount = f5;
    record.desaturation = f6;
    record.unk50 = 0;
    record.desaturateStart = f7;
    record.desaturateEnd = f8;
    record.bloomValues[0] = f9;
    record.bloomValues[1] = f10;
    record.bloomValues[2] = f11;
    record.bloomValues[3] = f12;
    record.bloomValues[4] = f13;
    record.ambientColor = LoadColour(color0);
    record.lightColor = LoadColour(color1);
    record.lightDirection = direction;
    record.secondLightColor = LoadColour(color2);
    record.secondLightDirection = direction;
    record.fogColor = LoadColour(color3);
    environment->recordIndex = 1;
    environment->isApplied = 0;
    WorldMessage message;
    WorldMessage_Init(&message, kObjMsgSceneLightingUpdated);
    World_SendToObjects(environment->world, &message);
}

// 0x8226A858. Copies the current record into the shader constants, scaling two colours by its intensity.
// The port's options have amounts for the sun and the sky's light.
void WorldEnvironment_Apply(WorldEnvironment* environment)
{
    const auto times = [](const Vec4& colour, float amount)
    { return Vec4{colour.x * amount, colour.y * amount, colour.z * amount, colour.w}; };
    const float skyLight = g_graphicsQuality.skyLight;
    const WorldEnvironmentRecord& record = environment->records[environment->recordIndex];
    WorldEnvironment_UpdateBlend(environment);
    EnvironmentConstants& constants = g_environmentConstants;
    constants.ambientColor = environment->usesAlternateAmbient && environment->hasAlternateAmbient ? record.alternateAmbientColor : record.ambientColor;
    constants.lightColor = times(ScaleVec4(record.lightColor, record.lightIntensity * record.intensity), g_graphicsQuality.sunlight);
    constants.lightDirection = record.lightDirection;
    constants.secondLightColor = times(ScaleVec4(record.secondLightColor, record.secondLightIntensity * record.intensity), skyLight);
    constants.secondLightDirection = record.secondLightDirection;
    WorldEnvironment_FillAmbientConstants(record.intensity);
    constants.ambientColor = times(constants.ambientColor, skyLight); // the draws take their own share of the rest
    constants.fogColor = record.blendedFogColor;
    constants.fogAmount = record.blendedFogAmount;
    constants.fogStart = record.blendedFogStart;
    constants.fogEnd = record.blendedFogEnd;
    constants.unk180 = record.unk130;
    constants.desaturation = record.blendedDesaturation;
    constants.desaturateStart = record.blendedDesaturateStart;
    constants.desaturateEnd = record.blendedDesaturateEnd;
    for (int i = 0; i < 4; ++i)
        constants.waterFogValues[i] = record.blendedWaterFogValues[i];
    constants.waterFogColor = record.blendedWaterFogColor;
    constants.waterEffectColor = record.blendedWaterEffectColor;
    constants.lightBoxes = environment->lightBoxes;
    environment->isApplied = 1;
}

// 0x8226A9D8. Fills the ambient SH constants with a hemisphere light whose top and bottom are the ambient colour
// at scaled values, then scales the first four coefficients of each channel.
void WorldEnvironment_FillAmbientConstants(float intensity)
{
    constexpr uint32_t kShOrder = 4;
    constexpr Vec4 kShScale = {0.886227f, 1.0233267f, 1.0233267f, 1.0233267f}; // kColourCoefficientScales
    EnvironmentConstants& constants = g_environmentConstants;
    Vec4 top = constants.ambientColor;
    Vec4 bottom = constants.ambientColor;
    ColorRGB_ScaleHSVValue(&top.x, g_environmentColorScales[4] * intensity);
    ColorRGB_ScaleHSVValue(&bottom.x, g_environmentColorScales[5] * intensity);
    top.w = 0.0f;
    bottom.w = 0.0f;

    const Vec4 direction{kVecNegUnitY.x, kVecNegUnitY.y, kVecNegUnitY.z, kVecNegUnitY.w}; // v69
    D3DXSHEvalHemisphereLight(kShOrder, &direction, top, bottom, constants.ambientRed, constants.ambientGreen, constants.ambientBlue);

    const float* const sources[] = {constants.ambientRed, constants.ambientGreen, constants.ambientBlue};
    Vec4* const targets[] = {&constants.scaledAmbientRed[0], &constants.scaledAmbientGreen[0], &constants.scaledAmbientBlue[0]};
    for (int i = 0; i < 3; ++i)
    {
        const float* source = sources[i];
        *targets[i] = {source[0] * kShScale.x, source[1] * kShScale.y, source[2] * kShScale.z,
                       source[3] * kShScale.w};
    }
}

// 0x82394020. Unless g_scriptEventFilter turns it down, appends a copy of the message to the list with the position
// (zero when null) and the two values. The Xbox doesn't check the allocation.
void ScriptEvents_Add(ScriptEventList* list, const void* message, const Vec4* position, float lifetime, float radius)
{
    if (!g_scriptEventFilter || !g_scriptEventFilter(list, static_cast<const int32_t*>(message)))
        return;
    auto* const node = static_cast<ScriptEventNode*>(Mem_Alloc(sizeof(ScriptEventNode)));
    ScriptEventLink* last = list;
    while (last->next)
        last = last->next;
    last->next = &node->link;
    node->link.next = nullptr;
    node->link.prev = last;
    std::memcpy(&node->event, message, kObjMsgSizes[static_cast<const WorldMessage*>(message)->type]);
    node->position = position ? *position : Vec4{};
    node->hearingRange = radius;
    node->lifeTime = lifetime;
}

// 0x823AE938. Unless g_frontendFilterMessage takes it, sends the world message to every scene as XUI message
// 0x08000004.
void App_BroadcastWorldMessage(void* message)
{
    if (g_frontendContext && g_frontendFilterMessage(g_frontendContext, message))
        return;
    App* app = g_app;
    if (!app)
        return;
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgSceneBegin || type == kObjMsgSceneEnd)
        app->ignoresStoppedWorld = 0;
    XuiWorldMessage xui{};
    XuiMessage_Init(&xui.message, 0x08000004);
    xui.worldMessage = message;
    SceneTable_ForEach(app->sceneTable, App_SendToScene, &xui.message);
}

namespace
{
constexpr int kIntroMovieScene = 26; // IngameView::sceneIds index, 0x128

// Pauses or resumes the top entry of one of the 0xB64 stacks for a movie, keeping isPaused in step.
void PauseTopSound(WorldMusic* block, const int32_t* stack, int32_t depth, bool pause)
{
    if (!depth)
        return;
    MusicTrack& entry = block->tracks[stack[depth - 1]];
    Audio_PauseSound(entry.sound, pause);
    entry.isPaused = pause;
}

void PauseTopSounds(GameWorld* world, bool pause)
{
    WorldMusic* const block = world->music;
    PauseTopSound(block, block->musicStack, block->musicDepth, pause);
    PauseTopSound(block, block->backgroundStack, block->backgroundDepth, pause);
}

void ResetMovieState(WorldMovie& movie, bool loop)
{
    movie.loops = loop;
    movie.frameRendered = 0;
    movie.state = 1;
    movie.lastTime = 0.0f;
    movie.time = 0.0f;
    movie.fadeInTime = 0.0f;
    movie.fadeOutStart = 0.0f;
}

// Closes each local player's intro movie scene and clears the movie's isShowingIntro.
void CloseIntroScenes(WorldMovie& movie)
{
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player)
            continue;
        ViewportLayoutStack* const owner = g_app->layoutStack;
        ViewportLayoutEntry* const top = ViewportLayoutStack_GetTop(owner);
        if (!top)
            continue;
        if (IngameView* const view = IngameView_FromPlayer(owner, top, player))
        {
            IngameView_GetIntroMovieScene(owner, player);
            UIScene_CloseSceneHandle(view, &view->sceneIds[kIntroMovieScene], 0);
        }
    }
    movie.isShowingIntro = 0;
}
} // namespace

// 0x823937A8. Makes and starts the world's movie. With DLC owned, the DLC level intro is read from the first player's
// storage unless it's installed in the content folder, as denut_install does; anything else is opened from disc.
void World_PlayMovie(GameWorld* world, const AssetId* id, int32_t flag, bool loop)
{
    WorldMovie& movie = world->movie;
    movie.renderFlags = flag ? 2 : 0;
    movie.movie = Movie_Create(0);
    const AssetId dlcIntro = AssetId_FromName("aid_xmv_banjoxdlc_levelintros_dlc1", 0);
    if (g_loadedDlcCount > 0 && Movie_SameAsset(&dlcIntro, id) && !assets::Content_Has(*id))
    {
        uint32_t size = 0;
        Profile* const player = g_session.players[0];
        if (!player->isSignedOut && Profile_IsDlcReady(player))
        {
            const AssetKey key(*id);
            if (FileManager_Contains(&key, static_cast<uint8_t>(Profile_GetDlcDatabase(player))))
            {
                movie.storageData = Storage_LoadAssetSync(id, g_session.players[0], 0, 1, 1);
                size = Asset_GetSize(movie.storageData);
            }
        }
        if (movie.storageData)
        {
            Movie* const created = movie.movie;
            if (XMedia2CreateXmvPlayerFromMemory(g_device, movie.storageData, size, &created->player) >= 0)
                Movie_Start(created, id);
        }
    }
    else
    {
        Movie_OpenAndStart(movie.movie, id);
    }
    ResetMovieState(movie, loop);
}

// 0x82393940. Opens and starts the movie in the world's next movie slot. A player it got is called once with
// g_notDrawingMovie clear, then the device is flushed.
void World_PreopenMovie(GameWorld* world, const AssetId* id)
{
    WorldMovie& movies = world->movie;
    movies.openedMovies[movies.openedCount] = Movie_Create(0);
    Movie_OpenAndStart(movies.openedMovies[movies.openedCount], id);
    LoadingScreen_KeepAlive();
    Movie* const movie = movies.openedMovies[movies.openedCount];
    if (!movie->isDrawnByXui && movie->player)
    {
        g_notDrawingMovie = 0;
        XMedia2Player_RenderNextFrame(movie->player, nullptr, nullptr);
        g_notDrawingMovie = 1;
    }
    D3DDevice_SetViewportEnabled(g_device, 1);
    LoadingScreen_KeepAlive();
    ++movies.openedCount;
}

// 0x82393A10. Plays the first movie World_PreopenMovie opened, stopping the current one; false when there
// is none.
bool World_PlayPreopenedMovie(GameWorld* world, int32_t flag, bool loop)
{
    WorldMovie& movie = world->movie;
    if (movie.openedCount <= 0)
        return false;
    if (movie.movie)
        World_StopMovie(world);
    Display_SetPresentPreset(2);
    movie.renderFlags = flag ? 2 : 0;
    --movie.openedCount;
    movie.movie = movie.openedMovies[0];
    ResetMovieState(movie, loop);
    for (int32_t i = 0; i < movie.openedCount; ++i)
        movie.openedMovies[i] = movie.openedMovies[i + 1];
    movie.openedMovies[movie.openedCount] = nullptr;
    return true;
}

// 0x82393AF0. Readies the world for its movie: outside the start intro, once the loading screen is up the file
// requests are waited out. Pauses the music, shows the skip prompt when asked and the intro scene of the kind.
void World_StartMoviePlayback(GameWorld* world, int32_t intro, int32_t skip)
{
    WorldMovie& movie = world->movie;
    if (g_loadingScreenReady && !Movie_SameAsset(&g_startIntroLevelId, &world->assetId))
    {
        for (;;)
        {
            bool idle;
            {
                std::lock_guard guard(g_fileManager->lock);
                idle = !FileManager_IsBusy(g_fileManager);
            }
            if (idle && g_fileManager->requests->IsEmpty())
                break;
            LoadingScreen_KeepAlive();
            platform::SleepThread(10);
        }
    }
    movie.wantsPause = 0;
    movie.overridesPause = 0;
    movie.state = 2;
    movie.skipPromptShown = 0;
    if (g_app)
        ViewportLayoutStack_SetLayout(g_app->layoutStack, g_uiWorld, 1);
    if (skip && g_session.hasFirstPlayer)
    {
        IngameView_ShowSkipPrompt(g_session.players[0]);
        movie.skipPromptShown = 1;
    }
    PauseTopSounds(world, true);
    XMPOverrideBackgroundMusic();
    if (!intro)
        return;
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
            IngameView_ShowIntroMovie(player, intro);
    }
    movie.isShowingIntro = 1;
    movie.raisesButtonBar = (intro >= 1 && intro <= 5) || intro == 8;
}

// 0x82393D00. Closes the intro scenes, then stops and frees the movie, putting the music back; frees its data.
void World_StopMovie(GameWorld* world)
{
    WorldMovie& movie = world->movie;
    if (movie.isShowingIntro)
        CloseIntroScenes(movie);
    if (movie.movie)
    {
        if (movie.skipPromptShown && g_session.hasFirstPlayer)
            IngameView_HideReturnUI(g_app->layoutStack, g_session.players[0], 0);
        PauseTopSounds(world, false);
        XMPRestoreBackgroundMusic();
        if (movie.state == 2 || movie.state == 4)
        {
            if (movie.movie->player)
                XMedia2Player_Stop(movie.movie->player, 0);
            movie.state = 1;
        }
        Movie_Destroy(movie.movie);
        movie.movie = nullptr;
        movie.state = 0;
    }
    if (movie.storageData)
    {
        Asset_Release(movie.storageData);
        movie.storageData = nullptr;
    }
}

// 0x82393EF0. Takes the playing movie from state 1 to 3, and from 2 or 3 to 4 once its player reports state 3 and
// pausing it succeeds.
void World_PauseMovie(GameWorld* world)
{
    WorldMovie& movie = world->movie;
    Movie* const playing = movie.movie;
    if (!playing)
        return;
    if (movie.state == 1)
    {
        movie.state = 3;
        return;
    }
    if (movie.state < 2 || movie.state > 3 || !playing->player)
        return;
    XMediaPlayerStatus status{};
    XMedia2Player_GetStatus(playing->player, &status);
    if (status.state == 3 && XMedia2Player_Pause(playing->player) >= 0)
        movie.state = 4;
}

// 0x82393F98. Takes the playing movie from state 3 or 4 back to 2; from 4 its player is resumed if it reports
// state 5, and the movie's isStarting is set.
void World_ResumeMovie(GameWorld* world)
{
    WorldMovie& movie = world->movie;
    Movie* const playing = movie.movie;
    if (!playing)
        return;
    if (movie.state == 4)
    {
        if (playing->player)
        {
            XMediaPlayerStatus status{};
            XMedia2Player_GetStatus(playing->player, &status);
            if (status.state == 5)
                XMedia2Player_Resume(playing->player);
            playing->isStarting = 1;
        }
    }
    else if (movie.state != 3)
    {
        return;
    }
    movie.state = 2;
}

// 0x8226A5B0. Pauses or resumes the level movie with overridesPause and wantsPause, then stops a looping one at its
// end or marks a finished one 5; while at 2 it runs the clock and hands the intro scenes where it is.
void World_UpdateMovie(GameWorld* world)
{
    WorldMovie& movie = world->movie;
    if (!movie.movie || movie.state == 0 || movie.state == 5)
        return;
    if (!movie.overridesPause)
    {
        if (world->state == 1)
            World_ResumeMovie(world);
        else
            World_PauseMovie(world);
    }
    else if (movie.wantsPause)
    {
        if (movie.state != 4)
            World_PauseMovie(world);
    }
    else if (movie.state == 4)
    {
        World_ResumeMovie(world);
        if (movie.state != 4)
            movie.overridesPause = 0;
    }

    if (movie.loops)
    {
        if (movie.time >= movie.movie->length)
        {
            World_StopMovie(world);
            return;
        }
    }
    else if (movie.movie->player)
    {
        XMediaPlayerStatus status{};
        XMedia2Player_GetStatus(movie.movie->player, &status);
        if (status.state == 7)
        {
            movie.state = 5;
            if (movie.isShowingIntro)
                CloseIntroScenes(movie);
            return;
        }
    }

    if (movie.state != 2)
        return;
    // While the intro scenes show, the clock only runs with frameRendered set.
    if (!movie.isShowingIntro || movie.frameRendered)
    {
        movie.lastTime = movie.time;
        movie.time = movie.lastTime + WorldFrameTime(world);
    }
    if (!movie.isShowingIntro)
        return;
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player)
            continue;
        const float position = movie.time;
        const float length = movie.movie->length;
        if (UIScene* const scene = IngameView_GetIntroMovieScene(g_app->layoutStack, player))
        {
            auto* const display = static_cast<IntroMovieDisplay*>(scene);
            display->movieTime = position;
            display->movieLength = length;
        }
    }
}

// 0x82384028. Makes the object the asset's params describe in the world, at the position (zero without one) with
// the angles (zero without them); without bodyStartsActive the asset's own is kept.
Object* World_CreateObjectAt(GameWorld* world, const AssetId* id, const Vec4* position, const float* angles,
                             float scale, uint32_t gameRef, uint32_t staysAfterGame, uint32_t bodyStartsActive)
{
    auto* const params = static_cast<AvatarParams*>(Asset_AllocCopy(id));
    if (!params)
        return nullptr;
    static const Vec4 kDefaultPosition = {0.0f, 0.0f, 0.0f, 0.0f}; // 0x82E2B730, made once from v77
    static const float kDefaultAngles[3] = {};                     // 0x8211729C
    const Vec4& at = position ? *position : kDefaultPosition;
    params->position[0] = at.x;
    params->position[1] = at.y;
    params->position[2] = at.z;
    const float* const turn = angles ? angles : kDefaultAngles;
    params->anglesAndScale[0] = turn[0];
    params->anglesAndScale[1] = turn[1];
    params->anglesAndScale[2] = turn[2];
    params->worldAddress = Caff_Address(world);
    params->anglesAndScale[3] = scale;
    params->gameRef = gameRef;
    params->staysAfterGame = staysAfterGame;
    if (bodyStartsActive)
        params->bodyStartsActive = bodyStartsActive;
    Object* const object = Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr);
    Mem_Free(params);
    return object;
}

// 0x82384248. The same with a rotation, none for null, in place of the angles.
Object* World_CreateObjectWithRotation(GameWorld* world, const AssetId* id, const Vec4* position, const Vec4* rotation)
{
    auto* const params = static_cast<AvatarParams*>(Asset_AllocCopy(id));
    if (!params)
        return nullptr;
    params->position[0] = position ? position->x : 0.0f;
    params->position[1] = position ? position->y : 0.0f;
    params->position[2] = position ? position->z : 0.0f;
    static const Vec4 kDefaultRotation = {0.0f, 0.0f, 0.0f, 1.0f}; // 0x82105F10
    AvatarParams_SetAnglesFromQuat(params, rotation ? rotation : &kDefaultRotation);
    params->worldAddress = Caff_Address(world);
    params->gameRef = 0;
    params->staysAfterGame = 0;
    params->anglesAndScale[3] = 1.0f;
    Object* const object = Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr);
    Mem_Free(params);
    return object;
}

namespace
{
// World_RemoveMatchingObjects's test: a local object in the groups (any without them), of the types (any without
// them); unless all is set, objects with gameRef bits must have leavingGameRef set.
bool RemovesObject(const WorldEntityObject* object, uint32_t groups, uint32_t types, bool all)
{
    const bool local = object->netObject ? NetObj_IsLocal(object->netObject) : object->isLocal != 0;
    if (!local)
        return false;
    if (groups && !(object->gameRef & groups))
        return false;
    if (!all && !object->leavingGameRef && object->gameRef)
        return false;
    return !types || (static_cast<uint32_t>(object->typeBits) & types);
}
} // namespace

// 0x823ACBD0. Takes out the world's matching objects and frees the waiting ones; the slot's listed blocks in the
// groups are announced as removed to its entities, then freed.
void World_RemoveMatchingObjects(GameWorld* world, uint32_t groups, uint32_t types, bool all)
{
    WorldObjectEntry* const end = InlineArray_End<WorldObjectEntry>(world->objects);
    for (WorldObjectEntry* it = InlineArray_Begin<WorldObjectEntry>(world->objects); it < end; ++it)
    {
        if (RemovesObject(it->object, groups, types, all))
            Entity_RemoveWithChildren(reinterpret_cast<Entity*>(it->object), 1);
    }
    WorldLink* previous = &world->arrivingObjects;
    for (WorldLink* link = previous->next; link; link = previous->next)
    {
        WorldEntityObject* const object = WorldEntityObject::FromLink(link);
        if (RemovesObject(object, groups, types, all))
            Object_DestroyAndFree(object);
        else
            previous = link;
    }
    LooseBlocks* const blocks = world->level->looseBlocks;
    // Removing an entry moves the later ones down onto it.
    auto* entry = InlineArray_Begin<LooseBlockEntry>(blocks->blocks);
    while (entry < InlineArray_End<LooseBlockEntry>(blocks->blocks))
    {
        if (!(entry->gameRef & groups))
        {
            ++entry;
            continue;
        }
        WorldMessageObject message{};
        WorldMessage_Init(&message, kObjMsgBanjoVehicleBlockSceneIdBlockRemoved);
        message.object = entry->block;
        const WorldLevel* const slot = blocks->world->level;
        Entity** const end = InlineArray_End<Entity*>(slot->vehicles);
        for (Entity** it = InlineArray_Begin<Entity*>(slot->vehicles); it < end; ++it)
            reinterpret_cast<WorldEntityObject*>(*it)->HandleMessage(&message);
        entry->block->drawFlags |= 0x10;
        vehicleBlock_UnregisterAndFree(entry->block);
        InlineArray_RemoveUnordered(&blocks->blocks, entry);
    }
}

// 0x823843C8. Queues the entity for removal on its world's 0x8DC list, once: it hears objMsgId_Scene_End unless
// isDialogActor is set, and lets go of its player slots. Without a world an entity on the 0x8D4 list is freed at once.
void Entity_QueueRemoval(Entity* entity)
{
    auto* const object = reinterpret_cast<WorldEntityObject*>(entity);
    GameWorld* const world = object->world;
    if (!world && object->insertLink.prev)
    {
        Object_DestroyAndFree(object);
        return;
    }
    if (object->removalLink.prev)
        return;
    if (world && !object->isDialogActor)
    {
        WorldMessage message;
        WorldMessage_Init(&message, kObjMsgSceneEnd);
        object->HandleMessage(&message);
    }
    if (object->removalLink.prev)
        return;
    WorldLink* last = &world->leavingObjects; // the Xbox reads it even without a world
    while (last->next)
        last = last->next;
    last->next = &object->removalLink;
    object->removalLink.prev = last;
    object->removalLink.next = nullptr;
    avatar_Hide(entity, 1);
    entity->queryMask = 0;
    entity->gridEntry.typeBits = 0;
}

// 0x823844A0. Queues the siblings' entities and their children's; filtered, only those whose gameRef shares bits
// with the root's and which have leavingGameRef set or no gameRef bits at all.
void EntityNode_QueueTreeRemoval(EntityNode* node, bool filtered, const Entity* root)
{
    const auto* const rootObject = reinterpret_cast<const WorldEntityObject*>(root);
    while (node)
    {
        if (node->firstChild)
            EntityNode_QueueTreeRemoval(node->firstChild, filtered, root);
        Entity* const entity = Entity_FromNode(node);
        node = node->nextSibling;
        if (filtered)
        {
            const auto* const object = reinterpret_cast<const WorldEntityObject*>(entity);
            const uint32_t bits = object->gameRef;
            if (!(rootObject->gameRef & bits) || (!object->leavingGameRef && bits))
                continue;
        }
        Entity_QueueRemoval(entity);
    }
}

// 0x82384340. Queues the entity's children for removal as above, then the entity.
void Entity_RemoveWithChildren(Entity* entity, int32_t filtered)
{
    EntityNode_QueueTreeRemoval(entity->node.firstChild, filtered != 0, entity);
    Entity_QueueRemoval(entity);
}

// 0x8238BA98
void WorldBounds_Set(WorldBounds* box, const Vec4* low, const Vec4* high)
{
    constexpr float kMargin = 5.0f; // unk_8211E780 and unk_8211E790
    box->lowCorner = Vec4{low->x - kMargin, low->y - kMargin, low->z - kMargin, low->w};
    box->highCorner = Vec4{high->x + kMargin, high->y + kMargin, high->z + kMargin, high->w};
    box->isSet = 1;
    for (int i = 0; i < 8; ++i)
    {
        box->corners[i] = Vec4{(i & 1 ? high : low)->x, (i & 2 ? high : low)->y, (i & 4 ? high : low)->z, 0.0f};
    }
}

// 0x82384818. The owner's callback, then every object on the 0x50C list, then the app's scenes.
void WorldMessages_Post(GameWorld* world, void* message)
{
    if (world->messageWorld && world->messageCallback)
        world->messageCallback(world->messageWorld, message);
    for (SceneListObject::Link* link = world->sceneObjects.next; link;)
    {
        SceneListObject* object = SceneListObject::FromLink(link);
        link = link->next;
        object->HandleMessage(message);
    }
    App_BroadcastWorldMessage(message);
}

// 0x82384910. Queues the object on its world's 0x528 list for World_Update to destroy, once; it hears
// objMsgId_Scene_End first.
void SceneListObject_QueueDestroy(SceneListObject* object)
{
    if (object->destroyLink.prev)
        return;
    WorldMessage message;
    WorldMessage_Init(&message, kObjMsgSceneEnd);
    object->HandleMessage(&message);
    if (object->destroyLink.prev)
        return;
    WorldLink* last = &object->world->sceneObjectsToDestroy;
    while (last->next)
        last = last->next;
    last->next = &object->destroyLink;
    object->destroyLink.prev = last;
    object->destroyLink.next = nullptr;
}

// 0x822CFFC0. Destroys and frees the entry's objects and blocks, tells the 0x89C objects with
// objMsgId_Actor_CourseRemoved, then unlinks and frees the entry.
void WorldPath_Destroy(WorldPath* entry)
{
    for (auto** it = InlineArray_Begin<WorldPathPart*>(entry->points);
         it < InlineArray_End<WorldPathPart*>(entry->points); ++it)
    {
        (*it)->Destroy(0);
        Mem_Free(*it);
    }
    for (auto** it = InlineArray_Begin<WorldPathPart*>(entry->segments);
         it < InlineArray_End<WorldPathPart*>(entry->segments); ++it)
    {
        (*it)->Destroy(0);
        Mem_Free(*it);
    }
    for (void** it = InlineArray_Begin<void*>(entry->followers); it < InlineArray_End<void*>(entry->followers); ++it)
        Mem_Free(*it);
    InlineArray_Free(&entry->points);
    InlineArray_Free(&entry->segments);
    InlineArray_Free(&entry->followers);
    WorldMessageObject message;
    WorldMessage_Init(&message, kObjMsgActorCourseRemoved);
    message.object = entry;
    GameWorld* const world = entry->world;
    for (WorldActorEntry* it = world->actors; it < world->actorsEnd; ++it)
        it->actor->HandleMessage(&message);
    // The Xbox links the first entry to the world's 0x53C as if it were an entry; here it has no previous.
    if (entry->previous)
        entry->previous->next = entry->next;
    else
        world->paths = entry->next;
    if (entry->next)
        entry->next->previous = entry->previous;
    entry->previous = nullptr;
    entry->next = nullptr;
    Mem_Free(entry);
}

// 0x82395100. Hands the message to every 0x7FC object of the type.
void World_SendToObjectsOfType(GameWorld* world, void* message, int32_t type)
{
    for (WorldObjectEntry* entry = InlineArray_Begin<WorldObjectEntry>(world->objects);
         entry < InlineArray_End<WorldObjectEntry>(world->objects); ++entry)
    {
        if (entry->type == type)
            entry->object->HandleMessage(message);
    }
}

WorldPadList* World_CurrentPadList(const GameWorld* world)
{
    return reinterpret_cast<WorldPadList*>(world->padLists->end - world->padLists->elementSize);
}

// 0x82395658
bool World_AreAllPadsConnected(GameWorld* world, WorldPad** first, WorldPad** second)
{
    *first = nullptr;
    *second = nullptr;
    bool connected = true;
    if (!world->padListCount)
        return connected;
    for (WorldPad* pad = World_CurrentPadList(world)->pad; pad; pad = pad->next)
    {
        if (pad->isConnected(pad))
            continue;
        connected = false;
        if (!*first)
            *first = pad;
        else if (!*second)
            *second = pad;
    }
    return connected;
}

// 0x82395468. Inserts a list headed by the pad after those whose priority isn't above its own; a list put last
// becomes the one in use, and the old last one stops being so.
WorldPadList* World_AttachPad(GameWorld* world, WorldPad* pad, const char* name, int32_t priority, uint8_t worksUnderMenus)
{
    Array* const lists = world->padLists;
    uint32_t index = 0;
    for (uint8_t* entry = lists->begin;
         entry < lists->end && priority >= reinterpret_cast<WorldPadList*>(entry)->priority;
         entry += lists->elementSize)
        ++index;

    const bool last = Array_Count(lists) == index;
    if (world->padListCount && last)
        reinterpret_cast<WorldPadList*>(lists->end - lists->elementSize)->isCurrent = 0;

    auto* const list = static_cast<WorldPadList*>(Array_InsertAt(&world->padLists, index));
    list->pad = pad;
    std::strncpy(list->name, name, sizeof(list->name));
    list->name[sizeof(list->name) - 1] = '\0';
    list->isCurrent = last;
    list->priority = priority;
    list->lastFrame = 0;
    list->worksUnderMenus = worksUnderMenus;
    ++world->padListCount;
    return list;
}

// 0x82395568. Removes the list the pad heads; when that was the one in use, the one before it comes back and
// each of its pads' sample runs. A pad heading no list removes from address 0, as on the Xbox.
void World_DetachPad(GameWorld* world, WorldPad* pad)
{
    const bool wasCurrent = (world->padListCount ? World_CurrentPadList(world)->pad : nullptr) == pad;
    Array* const lists = world->padLists;
    WorldPadList* found = nullptr;
    for (uint8_t* entry = lists->begin; entry < lists->end; entry += lists->elementSize)
    {
        if (reinterpret_cast<WorldPadList*>(entry)->pad == pad)
        {
            found = reinterpret_cast<WorldPadList*>(entry);
            break;
        }
    }
    Array_RemoveElement(lists, found);
    if (--world->padListCount == 0 || !wasCurrent)
        return;

    WorldPadList* const current = World_CurrentPadList(world);
    current->isCurrent = 1;
    for (WorldPad* each = current->pad; each; each = each->next)
        each->sample(each);
    current->lastFrame = -1;
}

// 0x8223A330. Claims a query slot of the world's grid and returns the slot's entry, its layers set to 0x2010F8BE.
WorldQuery* WorldQueries_ClaimQuery(WorldQueries* block)
{
    constexpr uint32_t kEntryMark = 0x2010F8BE;
    ObjectGrid* const grid = &block->world->objectGrid;
    WorldQuery* const entry = &block->queries[ObjectGrid_ClaimQuerySlot(grid)];
    entry->collisionLayers = kEntryMark;
    return entry;
}

// 0x823A16B8. Empties the entry in use, making its arrays the first time, and sets its value.
void WorldScripts_ResetStack(WorldScripts* block, int32_t value)
{
    ScriptStack& entry = block->stacks[block->stackIndex];
    if (entry.scripts)
        entry.scripts->end = entry.scripts->begin;
    else
        entry.scripts = Array_Create(sizeof(ScriptStackItem), 8); // 8 bytes on the Xbox
    if (entry.conditions)
        entry.conditions->end = entry.conditions->begin;
    else
        entry.conditions = Array_Create(sizeof(ScriptCondition), 8); // 28 bytes on the Xbox
    entry.popsWhenDone = value;
}

// 0x823A15F8. Pushes the script onto the entry in use, keeping it as the item's script when keep is set.
void World_PushScript(GameWorld* world, void* script, int32_t keep)
{
    WorldScripts& stack = world->scripts;
    auto* const item = static_cast<ScriptStackItem*>(Array_Push(&stack.stacks[stack.stackIndex].scripts));
    item->nextCommand = script;
    item->script = keep ? script : nullptr;
}

// 0x823A1658. Pushes a new entry for the script asset onto the world's script stack.
void World_PushScriptOnNewStack(GameWorld* world, void* script, int32_t value)
{
    ++world->scripts.stackIndex;
    WorldScripts_ResetStack(&world->scripts, value);
    World_PushScript(world, script, 1);
}

// 0x823998F0
bool World_CanTakeScriptRequest(const GameWorld* world)
{
    if (world->scriptRequests.holdCount)
        return false;
    const Array* cursors = world->scripts.stacks[world->scripts.stackIndex].scripts;
    if (cursors && cursors->end != cursors->begin)
        return false;
    return !world->cutscenePlayer->current && world->holds.holdCounts[1] == 0;
}

AssetId g_terroriumAct3LightSetupId; // 0x82E28D8C

// 0x82CF1740. The static initialiser of g_terroriumAct3LightSetupId.
void AssetId_FromName_aid_script_banjox_lightsetup_terrorium_a()
{
    g_terroriumAct3LightSetupId = AssetId_FromName("aid_script_banjox_lightsetup_terrorium_act3_main", 0);
}

static const bool s_lightSetupIdBuilt = (AssetId_FromName_aid_script_banjox_lightsetup_terrorium_a(), true);

// 0x8252D6F8. True for g_terroriumAct3LightSetupId and the ids in the script's supportedScripts array.
bool LevelScript_SupportsScript(LevelScript* script, const AssetId* id)
{
    if (Movie_SameAsset(&g_terroriumAct3LightSetupId, id))
        return true;
    if (!script->supportedScripts)
        return false;
    const Array* const ids = script->supportedScripts->array;
    const int32_t count = static_cast<int32_t>(Array_Count(ids));
    for (int32_t i = 0; i < count; ++i)
    {
        if (Movie_SameAsset(Array_At(ids, static_cast<uint32_t>(i)), id))
            return true;
    }
    return false;
}

// 0x82399828. Keeps the script asset and notes its id on the current level script when that records.
void WorldScriptRequests_NoteStartedScript(WorldScriptRequests* block, void* script, const AssetId* id)
{
    *static_cast<void**>(InlineArray_Push(&block->startedScripts)) = script;
    LevelScript* const level = Level_CurrentScript();
    if (!level || !level->keepsHandles || level->isReplay || !LevelScript_SupportsScript(level, id))
        return;
    *static_cast<AssetId*>(Array_Push(&level->notedAssets)) = *id;
    if (level->isRecording && !level->isReplay)
    {
        AssetId value = *id;
        level->recorder->RecordEvent(level, kLevelScriptEventPushWorldScript, &value);
    }
}

namespace
{
// Inlined at each use: adds a request and puts them in order again.
void PushRequest(WorldScriptRequests* block, uint32_t kind, const AssetId* id, int32_t priority)
{
    InlineArray& requests = block->requests;
    auto* const request = static_cast<WorldScriptRequest*>(InlineArray_Push(&requests));
    request->priority = static_cast<uint32_t>(priority);
    request->kind = kind;
    request->assetId = *id;
    InlineArray_Sort(&requests, WorldScriptRequest_ComparePriority);
}
} // namespace

// 0x8225F690. Takes the first request once nothing holds requests back: a cutscene to play, a dialog to queue or a
// script asset to run. False when there was none, or when the cutscene or dialog didn't start.
bool WorldScriptRequests_TakeNext(WorldScriptRequests* block)
{
    InlineArray& requests = block->requests;
    if (requests.end == requests.data || !World_CanTakeScriptRequest(block->world))
        return false;

    GameWorld* const world = block->world;
    auto* const request = InlineArray_Begin<WorldScriptRequest>(requests);
    bool taken = true;
    if (request->kind == 0)
    {
        if (CutscenePlayer_Play(world->cutscenePlayer, &request->assetId, 1, 0, 0))
        {
            block->waitsOnCutscene = 1;
            EntityGroupPauses_HoldOrRelease(&world->holds, 0xFFFF, 0);
            taken = false;
        }
    }
    else if (request->kind == 1)
    {
        block->waitedDialogId = Dialog_QueueAsset(world->level->dialogQueue, &request->assetId, 0, g_session.players[0], "", 0,
                                            nullptr, 0, 0, 0, 0, 0, 0);
        if (block->waitedDialogId != -1)
        {
            EntityGroupPauses_HoldOrRelease(&world->holds, 0xFFFF, 0);
            taken = false;
        }
    }
    else if (request->kind == 2)
    {
        if (void* const script = Asset_Get(&request->assetId, 0))
        {
            World_PushScriptOnNewStack(world, script, 1);
            WorldScriptRequests_NoteStartedScript(block, script, &request->assetId);
        }
    }
    InlineArray_Remove(&requests, request);
    return taken;
}

// 0x82399A48
int WorldScriptRequest_ComparePriority(const void* a, const void* b)
{
    const auto first = static_cast<int32_t>(static_cast<const WorldScriptRequest*>(a)->priority);
    const auto second = static_cast<int32_t>(static_cast<const WorldScriptRequest*>(b)->priority);
    return first < second ? -1 : first > second;
}

// 0x82399958
bool WorldScriptRequests_RequestScript(WorldScriptRequests* block, const AssetId* id, int32_t priority)
{
    constexpr uint32_t kRunScript = 2;
    PushRequest(block, kRunScript, id, priority);
    return WorldScriptRequests_TakeNext(block);
}

// 0x823999D0
bool WorldScriptRequests_RequestDialog(WorldScriptRequests* block, const AssetId* id, int32_t priority)
{
    constexpr uint32_t kQueueDialog = 1;
    PushRequest(block, kQueueDialog, id, priority);
    return WorldScriptRequests_TakeNext(block);
}

// 0x8225F4B8. Tests each condition; a met one queues the command after it, and a test returning 1 also drops the
// condition, the last one taking its place.
void ScriptConditions_Test(Array* conditions, GameWorld* world)
{
    uint8_t* end = conditions->end;
    for (uint8_t* entry = conditions->begin; entry < end; entry += conditions->elementSize)
    {
        auto* const condition = reinterpret_cast<ScriptCondition*>(entry);
        const int32_t met = g_scriptConditionTypes[condition->type].test(world, condition);
        if (!met)
            continue;
        if (ScriptCommandData* const next = condition->nextCommand)
        {
            WorldScripts& stack = world->scripts;
            auto* const item = static_cast<ScriptStackItem*>(Array_Push(&stack.stacks[stack.stackIndex].scripts));
            item->nextCommand = next;
            item->script = nullptr;
        }
        if (met != 1)
            continue;
        uint8_t* const last = conditions->end - conditions->elementSize;
        if (entry < last)
            std::memcpy(entry, last, conditions->elementSize);
        entry -= conditions->elementSize;
        end -= conditions->elementSize;
        conditions->end -= conditions->elementSize;
    }
}

// 0x8225F288. Runs the scripts of the stack entry in use, newest first: each command goes to the handlers until one
// owns it. A finished script is removed, and a finished entry with popsWhenDone set is popped. True once one finished.
bool World_RunScripts(GameWorld* world)
{
    WorldScripts& stack = world->scripts;
    ScriptStack* entry = &stack.stacks[stack.stackIndex];
    int32_t result = kScriptCommandDone;
    if (entry->conditions && !world->holds.holdCounts[1])
        ScriptConditions_Test(entry->conditions, world);
    if (!entry->scripts || entry->scripts->end == entry->scripts->begin)
        return false;

    uint8_t* begin = entry->scripts->begin;
    uint8_t* cursor = entry->scripts->end - entry->scripts->elementSize;
    while (cursor >= begin)
    {
        if (result != kScriptCommandDone)
            break;
        const bool begun = ScriptEvents_Find(&world->scriptEvents, kObjMsgSceneBegin) != nullptr;
        const bool unk2 = !begun && dword_82E19A18 == 1;
        int32_t handled;
        for (;;)
        {
            handled = kScriptCommandDone;
            if (g_scriptCommandHandlerCount > 0)
            {
                int32_t i = 0;
                for (;;)
                {
                    handled = g_scriptCommandHandlers[i](cursor, world, begun, unk2);
                    if (handled != kScriptCommandNotMine)
                        break;
                    if (++i >= g_scriptCommandHandlerCount)
                    {
                        handled = kScriptCommandDone;
                        break;
                    }
                }
                if (handled != kScriptCommandDone)
                    break;
            }
            auto* const command = reinterpret_cast<ScriptCommandData**>(cursor);
            *command = reinterpret_cast<ScriptCommandData*>(reinterpret_cast<uint8_t*>(*command) + (*command)->size);
        }

        result = handled;
        if (handled == kScriptCommandNop)
        {
            Array_RemoveElement(entry->scripts, cursor);
            begin = entry->scripts->begin;
            cursor = entry->scripts->end - entry->scripts->elementSize;
            if (cursor >= begin)
            {
                result = kScriptCommandDone;
                continue;
            }
            if (!entry->popsWhenDone)
                continue;
            if (stack.stackIndex > 0)
            {
                ScriptStack& top = stack.stacks[stack.stackIndex];
                if (top.scripts)
                {
                    Mem_Free(top.scripts);
                    top.scripts = nullptr;
                }
                if (top.conditions)
                {
                    Mem_Free(top.conditions);
                    top.conditions = nullptr;
                }
                --stack.stackIndex;
            }
            result = 1;
        }
        if (result == 1)
        {
            entry = &stack.stacks[stack.stackIndex];
            begin = entry->scripts->begin;
            cursor = entry->scripts->end - entry->scripts->elementSize;
            result = kScriptCommandDone;
        }
    }
    return result == kScriptCommandNop;
}

// 0x8225F138. While a cutscene or dialog it started plays, waits for it to end (true), then lets the world's 0x60
// groups go. Then runs the scripts, taking requests while none ran; true while scripts remain.
bool WorldScriptRequests_Update(WorldScriptRequests* block)
{
    GameWorld* const world = block->world;
    if (block->waitsOnCutscene)
    {
        CutscenePlayer* const player = world->cutscenePlayer;
        const Cutscene* const cutscene = player->current;
        const bool done = cutscene && !cutscene->isHeldByDialog && (cutscene->isSkipped || cutscene->time >= cutscene->length);
        if (!done)
            return true;
        CutscenePlayer_StopAll(player);
        block->waitsOnCutscene = 0;
        EntityGroupPauses_HoldOrRelease(&world->holds, 0xFFFF, 1);
    }
    else if (block->waitedDialogId != -1)
    {
        WorldLevel* const hud = world->level;
        RingQueueHolder* const queue = hud->dialogQueue;
        if (const Dialog* const dialog = Dialog_FindById(queue, block->waitedDialogId))
        {
            if (dialog->lineIndex != -3)
                return true;
            Dialog_StopCurrent(queue, block->waitedDialogId);
            hud->dialogAnswer = dialog->chosenButton;
        }
        block->waitedDialogId = -1;
        EntityGroupPauses_HoldOrRelease(&world->holds, 0xFFFF, 1);
    }

    if (!World_RunScripts(world))
    {
        while (WorldScriptRequests_TakeNext(&world->scriptRequests))
            World_RunScripts(world);
    }
    const Array* const cursors = world->scripts.stacks[world->scripts.stackIndex].scripts;
    return cursors && cursors->begin != cursors->end;
}

// 0x82391A48. The first world also resets the rumble state.
void WorldSetup_BeginLoad(WorldSetup* block, GameWorld* world)
{
    block->hasLoaded = 1;
    if (world == g_worldSlots[0].world)
    {
        g_rumbleEffects = Array_Create(sizeof(RumbleEffect), 8);
        g_isGameplayPaused = 0;
        for (RumbleMotors& pad : g_rumbleMotors)
            pad.isEnabled = 1;
    }
    g_placementShuffleCount = 0;
    g_placementSwapCount = 0;
    if (g_worldLoadHook)
        g_worldLoadHook();
    world->scripts.stackIndex = 0;
    WorldScripts_ResetStack(&world->scripts, 0);
}

// 0x8239EEB0
void WorldPendingTask_AddPlacement(WorldPendingTask* task, const Vec4* position, const Vec4* rotation, uint32_t kind,
                          uint32_t isInFrame, uint32_t id, uint32_t age)
{
    constexpr double kTwoPi = 0x1.921FB6p+2;
    constexpr double kPi = 0x1.921FB6p+1;
    constexpr double kInvPi = 0x1.45F306446F9B4p-2; // a value just under 1/pi
    auto* const entry = static_cast<WorldPendingTaskPlacement*>(InlineArray_Push(&task->placements));
    uint8_t bytes[4];
    BitStream stream{0, 0, bytes, sizeof(bytes), bytes, sizeof(bytes)};
    float axis[3];
    double angle = Quaternion_ToAxisAngle(rotation, axis);
    if (angle < 0.0)
        angle += kTwoPi;
    if (angle >= kPi)
    {
        angle = kTwoPi - angle;
        axis[0] = -axis[0];
        axis[1] = -axis[1];
        axis[2] = -axis[2];
    }
    auto quantised = static_cast<uint32_t>(static_cast<int64_t>(angle * kInvPi * 2048.0));
    if (quantised == 0x800)
        quantised = 0x7FF;
    BitStream_WriteBits(&stream, quantised, 11);
    BitStream_WriteCompressedUnitVector(axis, &stream);
    stream.bitOffset = 0;
    stream.byteOffset = 0;
    entry->rotation = static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, 32));
    Vector3_Store(entry->position, *position);
    entry->elementIdAndKind = static_cast<uint16_t>((kind << 13) | (id & 0x1FFF));
    entry->ageAndInFrame = static_cast<uint16_t>((isInFrame << 15) | (age & 0x7FFF));
}

// 0x8239F000. 11 bits of angle, from 0 to pi, then a compressed unit vector for the axis.
Vec4 Quaternion_Decompress32(const uint32_t* packed)
{
    uint8_t bytes[4];
    BitStream stream{0, 0, bytes, sizeof(bytes), bytes, sizeof(bytes)};
    BitStream_WriteBits(&stream, *packed, 32);
    stream.bitOffset = 0;
    stream.byteOffset = 0;
    const auto bits = static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, 11));
    constexpr double kPi = 3.1415927410125732; // dbl_82109BA0
    const double angle = (static_cast<double>(bits) + 0.5) * (1.0 / 2048.0) * kPi;
    float axis[3];
    BitStream_ReadCompressedUnitVector(&stream, axis);
    Vec4 rotation;
    Quaternion_FromAxisAngle(axis, static_cast<float>(angle), &rotation);
    return rotation;
}

// 0x8239F0C0
void WorldPendingTask_Destroy(WorldPendingTask* task)
{
    if (task->previous)
        task->previous->next = task->next;
    if (task->next)
        task->next->previous = task->previous;
    task->previous = nullptr;
    task->next = nullptr;
    InlineArray_Free(&task->placements);
    Mem_Free(task);
}

// 0x8239F528. A null level id still goes through the hook and Asset_Get.
void World_RunLevelScript(GameWorld* world)
{
    g_depthOfFieldRanges[0] = 0.0f;
    g_depthOfFieldRanges[1] = 0.0f;
    g_depthOfFieldRanges[2] = 0.0f;
    g_depthOfFieldRanges[3] = 0.0f;
    g_depthOfFieldRanges[4] = 0.8f;
    g_depthOfFieldFadeEnd = 0.0f;
    g_depthOfFieldFadeStart = 0.0f;

    AssetId id = 0;
    if (world->assetId)
    {
        id = world->assetId;
        AssetId_SetType(&id, AssetType_Script);
    }
    if (g_worldScriptIdHook)
        g_worldScriptIdHook(&id);
    void* script = Asset_Get(&id, 0);
    if (script)
    {
        World_PushScript(world, script, 1); // inlined on the Xbox
        WorldScriptRequests_NoteStartedScript(&world->scriptRequests, script, &id);
        if (WorldScriptRequests_Update(&world->scriptRequests))
            script = nullptr;
    }
    if (g_worldScriptHook)
        g_worldScriptHook(script);
    XuiPackage_Load(Level_IsShowdownTown(&world->assetId) ? 8 : 7, nullptr);
}

// 0x82391AF0. Takes the pending task left for this world's levelNumber while the world loads.
void WorldSetup_FinishLoad(WorldSetup* block, GameWorld* world)
{
    world->elementsId = 0;
    world->highElementsId = 0;
    if (world->assetId)
        World_RunLevelScript(world);
    Frontend_FinishIntro();

    for (WorldPendingTaskLink* link = g_pendingTasks.next; link; link = link->next)
    {
        auto* const task = static_cast<WorldPendingTask*>(link);
        if (task->levelNumber == world->pendingTaskWorld->levelNumber)
        {
            world->pendingTask = task;
            break;
        }
    }
    WorldSetup_LoadWorld(block, world);
    if (world->pendingTask)
    {
        WorldPendingTask_Destroy(world->pendingTask);
        world->pendingTask = nullptr;
    }
    Hooks_Call(17, reinterpret_cast<intptr_t>(world));
}

Struct82DF0930 unk_82DF0930[6];

namespace
{
LevelElementList* LoadElements(const AssetId* id, int16_t idOffset)
{
    auto* const list = static_cast<LevelElementList*>(Mem_Alloc(sizeof(LevelElementList)));
    list->count = 0;
    list->size = sizeof(LevelElementList);
    return LevelElementList_AppendAsset(id, list, idOffset);
}
} // namespace

// 0x82391BA0. The world load: resets the fade globals, builds the paths, physics and grids, and spawns the objects.
void WorldSetup_LoadWorld(WorldSetup* block, GameWorld* world)
{
    g_screenFadeColour = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    g_screenFadeRunning = 0;
    g_screenFadeBaseColour = 0xFF;
    g_screenFadeEndColour = kOpaqueBlack;
    g_screenFadeFirstColour = kOpaqueBlack;
    g_screenFadeDuration = 0.0f;
    g_screenFadeShown = 0;
    g_screenFadeTimeLeft = 0.0f;
    g_screenBlendRunning = 0;
    g_screenBlendFirstFrom = 0.0f;
    g_screenBlendShown = 0;
    g_screenBlendFirstTo = 0.0f;
    g_screenBlendHolds = 0;
    g_screenBlendFirst = 0.0f;
    g_screenBlendSecondFrom = 0.0f;
    g_screenBlendSecondTo = 0.0f;
    g_screenBlendSecond = 0.0f;
    g_screenBlendDuration = 0.0f;
    g_screenBlendTimeLeft = 0.0f;
    if (world->elementsId)
    {
        world->elementLists->lowIds = LoadElements(&world->elementsId, 0);
        if (world->highElementsId)
            world->elementLists->highIds = LoadElements(&world->highElementsId, 10000);
    }
    for (Struct82DF0930& slot : unk_82DF0930)
        slot.unk00 = 0;

    D3DDevice* const device = g_device;
    device->unk28B4 = 0;
    device->clipping &= ~0x3Fu;
    device->dirtyStates |= 0x80;
    device->dirtyStates |= 1ull << 44;

    const intptr_t arg = reinterpret_cast<intptr_t>(world);
    Hooks_Call(0, arg);
    PathMesh_Init(&world->navigation, world);
    if (world->reverbLevelsId)
        world->reverbLevels = static_cast<float*>(Asset_Get(&world->reverbLevelsId, 0));
    World_SpawnPendingBackground(world->setup.background);
    Physics_CreateHavokWorld(&world->physics, world);
    if (world->assetId)
        World_LoadLevelLightProbes(world);
    Hooks_Call(1, arg);
    ObjectGrid_Init(&world->objectGrid, world);
    World_InsertArrivingObjects(world);
    WorldPhysics_FlushQueues(&world->physics, world);
    LevelWater_BuildWhenDelayEnds(world->water);
    Hooks_Call(2, arg);
    if (g_frontendOnWorldInit)
        g_frontendOnWorldInit(g_frontendContext);

    QueuedObjectParams* const objects = world->setup.queuedObjects;
    for (int32_t i = 0; i < objects->paramsCount; ++i)
        World_CreateObjectFromParams(&objects->paramsIds[i], world);
    objects->paramsCount = 0;

    TurningParts_RunQueuedMotions(&world->turningParts, world);
    World_RunLevelElements(world);
    World_CreateCheckpointPaths(world, 0);
    World_InsertArrivingSceneObjects(world, world);
    World_InsertArrivingObjects(world);
    WorldNavigation_FinishMesh(&world->navigation);

    WorldMessage message;
    WorldMessage_Init(&message, kObjMsgSceneBegin);
    ScriptEvents_Add(&world->scriptEvents, &message, nullptr, 0.0f, 0.0f);
    App_BroadcastWorldMessage(&message);

    World_PrepareObjects(world);
    World_BeginSceneObjects(world);
    World_CreateNuttyAcresBackgroundCollision(world);
    World_BeginObjects(world);
    while (WorldLink* link = world->steppedSceneObjects.next)
        UnlinkWorldLink(link);
    world->updatedObjects.count = 0;
    world->updatedObjects.end = world->updatedObjects.data;
    Hooks_Call(3, arg);
    block->hasLoaded = 0;
}

namespace
{
// The "background" class's 472-byte params.
struct BackgroundParams : AvatarParams
{
    uint8_t unk1C0[4];
    float boundsAndTint[5]; // 0x1C4, WorldBackground's boundsAndTint
};
static_assert(sizeof(BackgroundParams) == 0x1D8);
} // namespace

// 0x823924A0. Makes the background object from the params asset, or from the defaults.
void World_CreateBackgroundObject(WorldBackground* background, const AssetId* model, const AssetId* animationId,
                                  const AssetId* animationEventsId)
{
    constexpr int32_t kBackgroundType = 4;
    BackgroundParams local;
    BackgroundParams* params;
    ObjCreateParams* const copy = Asset_AllocCopy(&background->paramsId);
    if (copy)
    {
        params = static_cast<BackgroundParams*>(copy);
    }
    else
    {
        AvatarParams_InitDefaults(&local);
        String_Printf(local.definitionName, sizeof(local.definitionName), "objDefId_%s", ObjectType_Name(kBackgroundType));
        local.size = sizeof(BackgroundParams);
        ObjCreateParams_SetTag(&local, 8);
        local.animationId = 0;
        local.boundsAndTint[0] = 0.0f;
        local.boundsAndTint[1] = 0.0f;
        local.boundsAndTint[2] = 1.0f;
        local.boundsAndTint[3] = 1.0f;
        local.boundsAndTint[4] = 1.0f;
        params = &local;
    }
    for (int i = 0; i < 5; ++i)
        params->boundsAndTint[i] = background->boundsAndTint[i];
    params->anglesAndScale[3] = 1.0f;
    params->worldAddress = Caff_Address(background->world);
    if (*model)
        params->modelId = *model;
    if (animationId && *animationId)
    {
        params->animationId = *animationId;
        if (animationEventsId && *animationEventsId)
            params->animationEventsId = *animationEventsId;
    }
    const LevelScript* const script = Level_CurrentScript();
    if (script && script->isReplay)
        params->hasCollisionSound = 0;
    Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr);
    if (copy)
        Mem_Free(copy);
}

// 0x823923C8. Makes the background a script queued, loading the Showdown Town DLC bundles for its DLC model first.
void World_SpawnPendingBackground(WorldBackground* background)
{
    if (background->paramsId)
    {
        const AssetId showdown = AssetId_FromName("aid_model_banjox_background_showdowntown_default", 0);
        if (Movie_SameAsset(&showdown, &background->modelId))
        {
            auto* const owner = reinterpret_cast<BundleOwner*>(g_currentWorldSlot ? g_currentWorldSlot->world : nullptr);
            const AssetId bundle = AssetId_FromName("aid_bundle_banjoxdlc_sdtdlc", 0);
            AssetBundle_Load(owner, &bundle, true, true, false);
            AssetBundle_LoadLocalized(owner, "aid_bundle_banjoxdlc_loctext_sdtdlc", true, false);
        }
        World_CreateBackgroundObject(background, &background->modelId, &background->animationId, &background->animationEventsId);
    }
    background->modelId = 0;
    background->paramsId = 0;
}

namespace
{
// The one-triangle collision the Nutty Acres background gets, and what it is built from.
HavokReferencedObject* g_triangleBody;      // 0x82E199F4, the body
HavokReferencedObject* g_triangleMeshShape; // 0x82E199F8, the extended mesh shape
HavokReferencedObject* g_triangleTreeShape; // 0x82E199FC, the MOPP tree shape over it
HavokReferencedObject* g_triangleMoppCode;  // 0x82E19A00, the tree's code
float* g_triangleVertices;                  // 0x82E19A04, the three vertices
uint16_t* g_triangleIndices;                // 0x82E19A08, the triangle's indices
uint8_t* g_triangleMaterialIndex;           // 0x82E19A0C, its material index
HavokMeshMaterial* g_triangleMaterial;      // 0x82E19A10, the material

// Whether the avatar's model is the Nutty Acres background.
bool AvatarIsNuttyAcres(const GameWorld* world, const AssetId* model)
{
    constexpr AssetId kNone = 0; // dword_82108278
    const auto* const avatar = static_cast<const Entity*>(world->background);
    if (!avatar)
        return false;
    const auto* const instance = reinterpret_cast<const ModelInstance*>(avatar->model);
    return Movie_SameAsset(instance ? &instance->assetId : &kNone, model);
}

template <typename T> void FreeBlock(T*& block)
{
    if (block)
        Mem_Free(block);
    block = nullptr;
}
} // namespace

// 0x82391F28. The position is a leftover register on the Xbox, taken as zero.
void World_CreateNuttyAcresBackgroundCollision(GameWorld* world)
{
    constexpr int32_t kShapeMemoryClass = 39;
    constexpr int32_t kMeshSize = 0xC0;
    constexpr int32_t kTreeSize = 0x40;
    constexpr float kConvexRadius = 0.05f; // flt_82D7669C
    constexpr int32_t kWeldingType = 5;
    static const AssetId model = AssetId_FromName("aid_model_banjox_background_nuttyacres_default", 0);
    if (!AvatarIsNuttyAcres(world, &model))
        return;
    g_triangleVertices = static_cast<float*>(Mem_AllocZeroed(9 * sizeof(float)));
    constexpr float kVertices[9] = {12.8f, -26.35f, 269.3f, 14.41f, -26.0f, 270.9f, 16.3f, -26.32f, 266.58f};
    std::memcpy(g_triangleVertices, kVertices, sizeof(kVertices));
    g_triangleIndices = static_cast<uint16_t*>(Mem_AllocZeroed(3 * sizeof(uint16_t)));
    g_triangleIndices[0] = 0;
    g_triangleIndices[1] = 1;
    g_triangleIndices[2] = 2;
    g_triangleMaterialIndex = static_cast<uint8_t*>(Mem_AllocZeroed(1));
    g_triangleMaterialIndex[0] = 0;

    void* const meshMemory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kMeshSize, kShapeMemoryClass);
    static_cast<HavokReferencedObject*>(meshMemory)->memSizeAndFlags = kMeshSize;
    g_triangleMeshShape = hkpExtendedMeshShape_ctor(meshMemory, kConvexRadius, 12);
    g_triangleMaterial = static_cast<HavokMeshMaterial*>(Mem_AllocZeroed(sizeof(HavokMeshMaterial)));
    g_triangleMaterial->surface = 19;
    g_triangleMaterial->flags = 4;
    HavokTrianglesSubpart part{};
    part.type = 0;
    part.materialIndexKind = 1;
    part.materialStride = sizeof(HavokMeshMaterial);
    part.materialIndices = g_triangleMaterialIndex;
    part.materialIndexStride = 1;
    part.materialCount = 1;
    part.materials = g_triangleMaterial;
    part.triangleCount = 1;
    part.vertices = g_triangleVertices;
    part.vertexStride = 3 * sizeof(float);
    part.vertexCount = 3;
    part.extrusion = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    part.indices = g_triangleIndices;
    part.indexStride = 3 * sizeof(uint16_t);
    part.indexKind = 1;
    part.flipsOddTriangles = 0;
    HavokExtendedMeshShape_AddTrianglesSubpart(g_triangleMeshShape, &part);

    HavokMoppCompilerInput input;
    hkpMoppCompilerInput_ctor(&input);
    input.unk1E = 1;
    g_triangleMoppCode =
        hkpMoppUtility_buildCode(g_triangleMeshShape ? HavokExtendedMeshShape_Container(g_triangleMeshShape) : nullptr, &input,
                                 nullptr);
    void* const treeMemory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kTreeSize, kShapeMemoryClass);
    static_cast<HavokReferencedObject*>(treeMemory)->memSizeAndFlags = kTreeSize;
    g_triangleTreeShape = hkpMoppBvTreeShape_ctor(treeMemory, g_triangleMeshShape, g_triangleMoppCode);
    hkpExtendedMeshShape_computeWeldingInfo(g_triangleMeshShape, g_triangleTreeShape, kWeldingType);
    constexpr Vec4 kIdentity{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
    g_triangleBody =
        RigidBody_CreateFixed(g_triangleTreeShape, world->background, 1.0f, 1.0f, Vec4{0.0f, 0.0f, 0.0f, 0.0f}, kIdentity);
    WorldPhysics_AddBody(&world->physics, g_triangleBody, 1);
}

// 0x823921E0. Takes the Nutty Acres background's collision out of the world and frees it.
void World_DestroyNuttyAcresBackgroundCollision(GameWorld* world)
{
    static const AssetId model = AssetId_FromName("aid_model_banjox_background_nuttyacres_default", 0);
    if (!AvatarIsNuttyAcres(world, &model))
        return;
    if (g_triangleBody)
    {
        WorldPhysics_RemoveBody(&world->physics, world, g_triangleBody, 1);
        hkReferencedObject_removeReference(g_triangleBody);
        g_triangleBody = nullptr;
    }
    if (g_triangleTreeShape)
    {
        HavokReferencedObject_RemoveReference(g_triangleTreeShape);
        // The Xbox drops the code without a null check.
        HavokReferencedObject_RemoveReference(g_triangleMoppCode);
        g_triangleTreeShape = nullptr;
        g_triangleMoppCode = nullptr;
    }
    if (g_triangleMeshShape)
    {
        HavokReferencedObject_RemoveReference(g_triangleMeshShape);
        g_triangleMeshShape = nullptr;
    }
    FreeBlock(g_triangleVertices);
    FreeBlock(g_triangleIndices);
    FreeBlock(g_triangleMaterialIndex);
    FreeBlock(g_triangleMaterial);
}

// 0x8238F658. Copies a version 6 light probes asset into the world's lightProbes and tells the objects.
void World_LoadLightProbesFromAsset(GameWorld* world, const AssetId* id)
{
    AssetKey key(*id);
    if (!FileManager_Contains(&key, 0xFF))
        return;
    LightProbes* const light = world->lightProbes;
    if (!light)
        return;
    const auto* const asset = static_cast<const LightProbesAsset*>(Asset_Get(id, 0));
    light->asset = asset;
    if (asset->version != 6)
    {
        Asset_Release(const_cast<LightProbesAsset*>(asset));
        light->asset = nullptr;
        return;
    }
    light->settings = asset->settings;
    light->probeCount = asset->probeCount;
    light->gridPointCount = asset->gridPointCount;
    for (int i = 0; i < 3; ++i)
        light->strengths[i] = asset->strengths[i];
    std::memcpy(&light->baseRed, asset->baseLight, 0x70);
    std::memcpy(light->upperBaseLight, asset->upperBaseLight, sizeof(light->upperBaseLight));
    light->regionCount = asset->regionCount;
    std::memcpy(light->regions, asset->regions, sizeof(light->regions));
    light->isLoaded = 1;
    light->isOn = 1;
    light->probes = asset->probes;
    light->probeIndices = reinterpret_cast<const uint16_t*>(light->probes + ((light->probeCount * 56 + 3) & ~3));
    light->heights = reinterpret_cast<const uint8_t*>(light->probeIndices) + ((light->gridPointCount * 2 + 3) & ~3);

    WorldMessage message;
    WorldMessage_Init(&message, kObjMsgSceneLightingUpdated);
    World_SendToObjects(world, &message);
}

// 0x8238F5C8. Loads the light probes named by the world's asset, or by the script's replayLevel while isReplay is set.
void World_LoadLevelLightProbes(GameWorld* world)
{
    const LevelScript* script = Level_CurrentScript();
    const AssetId* source = &world->assetId;
    if (script && script->isReplay)
    {
        script = Level_CurrentScript();
        source = script ? &script->replayLevel : nullptr;
    }
    if (!*source)
        return;
    AssetId id = *source;
    AssetId_SetType(&id, AssetType_LightProbes);
    World_LoadLightProbesFromAsset(world, &id);
}

// 0x823848A0. Hands objMsgId_Scene_Begin to the 0x524 objects; the Xbox passes world + 0x508.
void World_BeginSceneObjects(GameWorld* world)
{
    if (!world->steppedSceneObjects.next)
        return;
    WorldMessage message;
    WorldMessage_Init(&message, kObjMsgSceneBegin);
    for (WorldLink* link = world->steppedSceneObjects.next; link; link = link->next)
        SceneListObject::FromUpdateLink(link)->HandleMessage(&message);
}

// 0x82394308. Hands objMsgId_Scene_Begin to the 0x888 actors that aren't leaving; the Xbox passes world + 0x7F8.
// One that hears it after its objMsgId_Scene_End would stay a user of its streamed textures once it's gone.
void World_BeginObjects(GameWorld* world)
{
    InlineArray& actors = world->updatedObjects;
    if (actors.end == actors.data)
        return;
    WorldMessage message;
    WorldMessage_Init(&message, kObjMsgSceneBegin);
    for (auto** it = InlineArray_Begin<WorldEntityObject*>(actors); it < InlineArray_End<WorldEntityObject*>(actors); ++it)
    {
        if (!(*it)->removalLink.prev)
            (*it)->HandleMessage(&message);
    }
    if (actors.count > 5)
        WorldPhysics_SplitIslands(&world->objectsWorld->physics);
}

// 0x82394398. Hands objMsgId_Scene_Prepare to every 0x888 actor; the Xbox passes world + 0x7F8.
void World_PrepareObjects(GameWorld* world)
{
    InlineArray& actors = world->updatedObjects;
    if (actors.end == actors.data)
        return;
    WorldMessage message;
    WorldMessage_Init(&message, kObjMsgScenePrepare);
    for (auto** it = InlineArray_Begin<WorldEntityObject*>(actors); it < InlineArray_End<WorldEntityObject*>(actors); ++it)
        (*it)->HandleMessage(&message);
}

// 0x8238B010. Hands the message to every object: the buckets, then the retired and the pending list.
void WorldObjectHolder_SendMessage(WorldObjectHolder* objects, void* message)
{
    WorldObjects* const lists = objects->objects;
    for (WorldLink& bucket : lists->buckets)
    {
        for (WorldLink* link = bucket.next; link; link = link->next)
            WorldObject::FromLink(link)->HandleMessage(message);
    }
    for (WorldLink* link = lists->retired.next; link; link = link->next)
        WorldObject::FromLink(link)->HandleMessage(message);
    for (WorldLink* link = lists->pending.next; link; link = link->next)
        WorldObject::FromLink(link)->HandleMessage(message);
}

// 0x8238B0E8. Holds the asset for three more world steps before it's released.
void WorldObjectHolder_HoldAsset(WorldObjectHolder* objects, void* asset)
{
    const WorldAssetHold hold{asset, 3};
    std::memcpy(InlineArray_Push(&objects->assetHolds), &hold, objects->assetHolds.elementSize);
}

// 0x8238AB30. "effect_sfx" is {index, cue} pairs; the Xbox stores each cue at 0x1C + index * 4 unchecked, the
// port keeps the four that land on cues.
WorldObjectHolder* WorldMaterials_Create(GameWorld* world)
{
    auto* const objects = static_cast<WorldObjectHolder*>(Mem_AllocZeroed(sizeof(WorldObjectHolder)));
    objects->world = world;
    objects->objects = static_cast<WorldObjects*>(Mem_AllocZeroed(sizeof(WorldObjects)));
    InlineArray_Init(&objects->assetHolds, sizeof(WorldAssetHold), 64, 0);
    AssetId id = 0;
    void** const textures[] = {&objects->iceOverlay, &objects->iceNormalMap, &objects->rustOverlay, &objects->rustNormalMap, &objects->empBolt};
    const char* const names[] = {"iceoverlay", "icenormalmap", "rustoverlay", "rustnormalmap", "empbolt"};
    for (std::size_t i = 0; i < std::size(names); ++i)
    {
        if (NamedAssets_Find(names[i], &id))
            *textures[i] = Asset_Get(&id, 0);
    }
    NamedAssets_Find("effect_sfx", &id);
    if (!id)
        return objects;
    auto* const pairs = static_cast<const uint32_t*>(Asset_Get(&id, 0));
    if (!pairs)
        return objects;
    const uint32_t count = Asset_GetSize(const_cast<uint32_t*>(pairs)) / 8;
    for (uint32_t i = 0; i < count; ++i)
    {
        const uint32_t cue = pairs[i * 2 + 1];
        switch (pairs[i * 2])
        {
        case 0: objects->boltCue = cue; break;
        case 1: objects->prizeCue = cue; break;
        case 2: objects->rewardCue = cue; break;
        case 3: objects->hidesAmbientEffects = static_cast<int32_t>(cue); break;
        default: break;
        }
    }
    Asset_Release(const_cast<uint32_t*>(pairs));
    return objects;
}

// 0x8238ACC8. Each object's deleting destructor takes it off its list.
void WorldObjectHolder_Destroy(WorldObjectHolder* objects)
{
    WorldObjects* const lists = objects->objects;
    for (WorldLink& bucket : lists->buckets)
    {
        while (bucket.next)
            delete WorldObject::FromLink(bucket.next);
    }
    while (lists->retired.next)
        delete WorldObject::FromLink(lists->retired.next);
    while (lists->pending.next)
        delete WorldObject::FromLink(lists->pending.next);
    Mem_Free(lists);
    for (auto* hold = InlineArray_Begin<WorldAssetHold>(objects->assetHolds);
         hold < InlineArray_End<WorldAssetHold>(objects->assetHolds); ++hold)
        Asset_Release(hold->asset);
    InlineArray_Free(&objects->assetHolds);
    for (void* texture : {objects->iceOverlay, objects->iceNormalMap, objects->rustOverlay, objects->rustNormalMap, objects->empBolt})
    {
        if (texture)
            Asset_Release(texture);
    }
    for (ModelInstance* instance : objects->digitModels)
    {
        if (instance)
            DelayedRelease_Free(instance);
    }
    Mem_Free(objects);
}

// 0x8238EA20. Tells everything the body is going, frees its particles and drops its 0x6E0 entry.
void World_AnnounceBodyRemoval(GameWorld* world, void* body)
{
    WorldMessageRigidBody message;
    WorldMessage_Init(&message, kObjMsgSceneRigidBodyRemoved);
    if (body)
    {
        message.owner = HavokEntity_UserData(body);
        message.body = body;
    }
    World_SendToObjects(world, &message);
    WorldObjectHolder_SendMessage(world->objectHolder, &message);
    ParticleEmitters_FreeParticlesWithBody(&world->particles, body);
    if (body)
        BreakOffPartsRegistry_RemoveBody(world->physics.breakOffParts, body);
}

// 0x8238E990. A body still queued to be added just leaves the queue; otherwise it's taken out of the hkpWorld.
void WorldPhysics_RemoveBody(WorldPhysics* block, GameWorld* world, void* body, int32_t)
{
    for (void** queued = QueueBegin(block->bodiesToAdd); queued < QueueEnd(block->bodiesToAdd); ++queued)
    {
        if (*queued == body)
        {
            InlineArray_Remove(&block->bodiesToAdd, queued);
            return;
        }
    }
    if (!world->isTearingDown)
        World_AnnounceBodyRemoval(world, body);
    int32_t result;
    hkpWorld_RemoveEntity(&result, t_threadContext.world, body);
}

// 0x8238EAB0. An action still queued to be added just leaves the queue; one in the hkpWorld is taken out at once.
void WorldPhysics_RemoveAction(WorldPhysics* block, void* action)
{
    for (void** queued = QueueBegin(block->actionsToAdd); queued < QueueEnd(block->actionsToAdd); ++queued)
    {
        if (*queued == action)
        {
            InlineArray_Remove(&block->actionsToAdd, queued);
            return;
        }
    }
    if (HavokAction_World(action))
        hkpWorld_RemoveActionImmediately(t_threadContext.world, action);
}

// 0x8238EB08. A phantom still queued for removal only leaves that queue.
void WorldPhysics_AddPhantom(WorldPhysics* block, void* phantom, int32_t now)
{
    for (void** queued = QueueBegin(block->phantomsToRemove); queued < QueueEnd(block->phantomsToRemove); ++queued)
    {
        if (*queued == phantom)
        {
            InlineArray_Remove(&block->phantomsToRemove, queued);
            return;
        }
    }
    if (now)
        hkpWorld_AddPhantom(t_threadContext.world, phantom);
    else
        *static_cast<void**>(InlineArray_Push(&block->phantomsToAdd)) = phantom;
}

// 0x8238EB90
void WorldPhysics_RemovePhantom(WorldPhysics* block, void* phantom, int32_t immediately)
{
    for (void** queued = QueueBegin(block->phantomsToAdd); queued < QueueEnd(block->phantomsToAdd); ++queued)
    {
        if (*queued == phantom)
        {
            InlineArray_Remove(&block->phantomsToAdd, queued);
            return;
        }
    }
    if (!HavokPhantom_World(phantom))
        return;
    if (immediately)
        hkpWorld_RemovePhantom(t_threadContext.world, phantom);
    else
        *static_cast<void**>(InlineArray_Push(&block->phantomsToRemove)) = phantom;
}

// 0x8239F850. Plays a cue in the world's workspace, at the position when there is one, and tells the level script.
void* World_PlayCue(GameWorld* world, const uint32_t* cue, const Vec4* position, const Vec4* direction,
                    float volume)
{
    void* handle;
    if (position)
        handle = audioMainPlayHashPosDir(cue, &position->x, direction ? &direction->x : nullptr, world->audioWorkspace,
                                         volume);
    else
        handle = Audio_PlayCueHash(cue, world->audioWorkspace, volume);
    LevelScript_RecordCue(nullptr, cue, position, direction, world->audioWorkspace, false, nullptr, volume);
    return handle;
}

// 0x8238E8E8. A body still queued to be removed just leaves the queue; otherwise it's added to the hkpWorld and its
// owner told.
void WorldPhysics_AddBody(WorldPhysics* block, void* body, int32_t startsInactive)
{
    for (void** queued = QueueBegin(block->bodiesToRemove); queued < QueueEnd(block->bodiesToRemove); ++queued)
    {
        if (*queued == body)
        {
            InlineArray_Remove(&block->bodiesToRemove, queued);
            return;
        }
    }
    hkpWorld_AddEntity(t_threadContext.world, body, startsInactive == 0 ? 1 : 0);
    WorldMessageBody message;
    WorldMessage_Init(&message, kObjMsgAvatarSceneInsertHavok);
    message.body = body;
    if (auto* const owner = static_cast<Entity*>(HavokEntity_UserData(body)))
        SendToOwner(owner, &message);
}

// 0x8233D8E8. Whether the map holds the key.
bool* hkMap_hasKey(bool* out, HavokMap* map, void* key)
{
    *out = hkMap_findKey(map, reinterpret_cast<uintptr_t>(key)) <= map->hashMod;
    return out;
}

// 0x8233CAC0. Frees the body's entry and its arrays, then forgets the body.
void BreakOffPartsRegistry_RemoveBody(BreakOffPartsRegistry* block, void* body)
{
    bool found;
    if (!*hkMap_hasKey(&found, &block->breakableOfBody, body))
        return;
    const int32_t index = hkMap_getWithDefault(&block->breakableOfBody, reinterpret_cast<uintptr_t>(body), -1);
    hkMap_dtor(&block->breakables[index].partOfShapeKey);
    for (int32_t i = 0; i < block->breakables[index].parts.size; ++i)
    {
        HavokArray& items = static_cast<BreakOffPart*>(block->breakables[index].parts.data)[i].shapeKeys;
        if (!(items.capacityAndFlags & kHavokArrayDontDeallocate))
            hkThreadMemory_deallocateChunk(t_havokThreadMemory, items.data,
                                           (items.capacityAndFlags & kHavokArrayCapacityMask) * 4, 23);
    }
    HavokArray& array = block->breakables[index].parts;
    if (!(array.capacityAndFlags & kHavokArrayDontDeallocate))
        hkThreadMemory_deallocateChunk(t_havokThreadMemory, array.data,
                                       (array.capacityAndFlags & kHavokArrayCapacityMask) *
                                           static_cast<int32_t>(sizeof(BreakOffPart)), 23);
    array.data = nullptr;
    array.size = 0;
    array.capacityAndFlags = kHavokArrayDontDeallocate | (array.capacityAndFlags & kHavokArrayLocked);
    block->breakables[index].body = nullptr;
    hkMap_removeAt(&block->breakableOfBody, hkMap_findKey(&block->breakableOfBody, reinterpret_cast<uintptr_t>(body)));
}

namespace
{
constexpr int32_t kItemTaken = 0xFFFFF;           // an entry's heldPartIndices item once that part is broken off
constexpr uint32_t kPropertyFirstIndex = 0x2004; // a part's first index into heldPartIndices of what it holds up
constexpr uint32_t kPropertyEndIndex = 0x2005;   // and one past its last

// Marks every heldPartIndices index of the item taken.
void TakeItem(BreakOffBody* entry, int32_t item)
{
    auto* const indices = static_cast<int32_t*>(entry->heldPartIndices.data);
    for (int32_t i = 0; i < entry->heldPartIndices.size; ++i)
    {
        if (indices[i] == item)
            indices[i] = kItemTaken;
    }
}

void AppendKeys(std::vector<uint32_t>* keys, const BreakOffPart& item)
{
    const auto* const itemKeys = static_cast<const uint32_t*>(item.shapeKeys.data);
    keys->insert(keys->end(), itemKeys, itemKeys + item.shapeKeys.size);
}

// Places the item on the entry's body as it is now.
void PlaceItem(void* body, const BreakOffPart& item, const void* parentBody)
{
    const Matrix44 parent = HavokRigidBody_Transform(parentBody);
    Matrix44 transform;
    hkTransform_setMul(&transform, &item.transform, &parent);
    hkpRigidBody_setTransform(body, &transform);
}

// 0x8233D1F0. The items the part holds up (its properties 0x2004 to 0x2005 over heldPartIndices) that are still
// off the world and neither motion type 6 nor 7 are placed, put in the system and broken off in turn.
void BreakOffPartsRegistry_BreakOffHeldParts(BreakOffPartsRegistry* block, void* part, BreakOffBody* entry,
                         std::vector<uint32_t>* keys, HavokPhysicsSystem* system)
{
    if (!HavokEntity_HasProperty(part, kPropertyFirstIndex))
        return;
    const uint32_t first = HavokEntity_PropertyValue(part, kPropertyFirstIndex);
    const uint32_t end = HavokEntity_PropertyValue(part, kPropertyEndIndex);
    if (!entry->heldPartIndices.size)
        return;
    for (uint32_t i = first; i < end; ++i)
    {
        const int32_t index = static_cast<const int32_t*>(entry->heldPartIndices.data)[i];
        if (index == kItemTaken)
            continue;
        const BreakOffPart& item = static_cast<const BreakOffPart*>(entry->parts.data)[index];
        void* const body = item.body;
        if (HavokEntity_World(body))
            continue;
        const uint8_t motion = HavokEntity_MotionType(body);
        if (motion == 6 || motion == 7)
            continue;
        PlaceItem(body, item, entry->body);
        AppendKeys(keys, item);
        int32_t count = 0;
        void* const* const bodies = HavokPhysicsSystem_RigidBodies(system, &count);
        if (std::find(bodies, bodies + count, body) == bodies + count)
            hkpPhysicsSystem_AddRigidBody(system, body);
        TakeItem(entry, index);
        BreakOffPartsRegistry_BreakOffHeldParts(block, body, entry, keys, system);
    }
}
} // namespace

// 0x8233D498. Unless the item at the key is already in a world, it takes the body's velocities and place and goes
// into a physics system with what it holds up. Their keys leave the body's shape (type 10 or 11), the reference is
// kept for World_Update, and the system joins the body's world either way.
void* BreakOffPartsRegistry_BreakOffPart(BreakOffPartsRegistry* block, void* body, int32_t key)
{
    HavokPhysicsSystem system;
    hkpPhysicsSystem_ctor(&system);
    std::vector<uint32_t> keys;
    void* part = nullptr;
    const int32_t index = hkMap_getWithDefault(&block->breakableOfBody, reinterpret_cast<uintptr_t>(body), -1);
    BreakOffBody* const entry = &block->breakables[index];
    const int32_t itemIndex = hkMap_getWithDefault(&entry->partOfShapeKey, static_cast<uint32_t>(key), 0);
    const BreakOffPart& item = static_cast<const BreakOffPart*>(entry->parts.data)[itemIndex];
    if (!HavokEntity_World(item.body))
    {
        part = item.body;
        HavokEntity_SetQuality(part, 4);
        const Vec4 linear = HavokRigidBody_LinearVelocity(body);
        const Vec4 angular = HavokRigidBody_AngularVelocity(body);
        hkpRigidBody_setLinearVelocity(part, &linear);
        hkpRigidBody_setAngularVelocity(part, &angular);
        PlaceItem(part, item, body);
        hkpPhysicsSystem_AddRigidBody(&system, part);
        TakeItem(entry, itemIndex);
        BreakOffPartsRegistry_BreakOffHeldParts(block, part, entry, &keys, &system);
        if (block->brokenPartCount == (block->brokenPartCapacity & 0x3FFFFFFF))
            hkArrayUtil__reserveMore(&block->brokenParts, sizeof(BrokenOffPart));
        block->brokenParts[block->brokenPartCount++] = BrokenOffPart{body, key, part};
        AppendKeys(&keys, item);
    }
    if (!keys.empty())
    {
        const int32_t type = HavokShape_Type(HavokEntity_Shape(body));
        if (type == 10 || type == 11)
            hkpBreakOffPartsUtil_DisableShapeKeys(body, keys.data(), static_cast<int32_t>(keys.size()));
    }
    hkpWorld_AddPhysicsSystem(HavokEntity_World(body), &system);
    hkpPhysicsSystem_dtor(&system);
    return part;
}

BreakOffPartsRegistry::BreakOffPartsRegistry()
    : breakables(nullptr), breakableCount(0), breakableCapacity(kHavokArrayDontDeallocate), brokenParts(nullptr), brokenPartCount(0),
      brokenPartCapacity(kHavokArrayDontDeallocate)
{
    hkMap_ctor(&breakableOfBody);
}

// 0x8233C5A8. Frees each entry with a body, its items' key arrays and the references.
BreakOffPartsRegistry::~BreakOffPartsRegistry()
{
    constexpr int32_t kArrayMemoryClass = 23;
    for (int32_t i = 0; i < breakableCount; ++i)
    {
        BreakOffBody& entry = breakables[i];
        if (!entry.body)
            continue;
        hkMap_dtor(&entry.partOfShapeKey);
        for (int32_t j = 0; j < entry.parts.size; ++j)
        {
            HavokArray& keys = static_cast<BreakOffPart*>(entry.parts.data)[j].shapeKeys;
            if (keys.capacityAndFlags >= 0)
                hkThreadMemory_deallocateChunk(t_havokThreadMemory, keys.data,
                                               static_cast<int32_t>(sizeof(uint32_t)) * keys.capacityAndFlags,
                                               kArrayMemoryClass);
        }
        HavokArray& items = entry.parts;
        if (items.capacityAndFlags >= 0)
            hkThreadMemory_deallocateChunk(
                t_havokThreadMemory, items.data,
                static_cast<int32_t>(sizeof(BreakOffPart)) * (items.capacityAndFlags & kHavokArrayCapacityMask),
                kArrayMemoryClass);
        items.data = nullptr;
        items.size = 0;
        items.capacityAndFlags = kHavokArrayDontDeallocate | (items.capacityAndFlags & kHavokArrayLocked);
    }
    if (brokenPartCapacity >= 0)
        hkThreadMemory_deallocateChunk(
            t_havokThreadMemory, brokenParts,
            static_cast<int32_t>(sizeof(BrokenOffPart)) * (brokenPartCapacity & kHavokArrayCapacityMask),
            kArrayMemoryClass);
    hkMap_dtor(&breakableOfBody);
    if (breakableCapacity >= 0)
        hkThreadMemory_deallocateChunk(
            t_havokThreadMemory, breakables,
            static_cast<int32_t>(sizeof(BreakOffBody)) * (breakableCapacity & kHavokArrayCapacityMask),
            kArrayMemoryClass);
}

// 0x8233C550, the deleting destructor: Mem_Alloc made it.
void BreakOffPartsRegistry::operator delete(void* p)
{
    Mem_Free(p);
}

// 0x8233CBF8. Each contact's shape key, once, breaks its item off when the item's body is off the world and neither
// motion type 6 nor 7: the part takes the body's velocities and place and goes into the system with what it holds
// up. Off a body of motion type 6 or 7 the part gets an impulse against the contact's normal.
int32_t BreakOffPartsRegistry::BreakOffSubPart(const HavokBreakOffEvent* event, std::vector<uint32_t>* keys,
                                               HavokPhysicsSystem* system)
{
    constexpr uint32_t kPropertyBreaksNothingOff = 0x201C; // a touching body with it breaks nothing off
    void* const body = event->body;
    std::vector<uint32_t> seen;
    for (int32_t i = 0; i < event->pointCount; ++i)
    {
        const HavokBreakOffPoint& point = event->points[i];
        if (point.body && HavokEntity_HasProperty(point.body, kPropertyBreaksNothingOff))
            continue;
        const uint32_t key = point.shapeKey;
        const bool repeated = std::find(seen.begin(), seen.end(), key) != seen.end();
        seen.push_back(key);
        if (repeated)
            continue;
        const int32_t index = hkMap_getWithDefault(&breakableOfBody, reinterpret_cast<uintptr_t>(body), -1);
        if (index == -1)
            continue;
        BreakOffBody* const entry = &breakables[index];
        const int32_t itemIndex = hkMap_getWithDefault(&entry->partOfShapeKey, key, 0);
        const BreakOffPart& item = static_cast<const BreakOffPart*>(entry->parts.data)[itemIndex];
        void* const part = item.body;
        if (HavokEntity_World(part))
            continue;
        const uint8_t motion = HavokEntity_MotionType(part);
        if (motion == 6 || motion == 7)
            continue;
        if (HavokEntity_Quality(part) != 5)
            HavokEntity_SetQuality(part, 4);
        const Vec4 linear = HavokRigidBody_LinearVelocity(body);
        const Vec4 angular = HavokRigidBody_AngularVelocity(body);
        hkpRigidBody_setLinearVelocity(part, &linear);
        hkpRigidBody_setAngularVelocity(part, &angular);
        PlaceItem(part, item, body);
        int32_t count = 0;
        void* const* const bodies = HavokPhysicsSystem_RigidBodies(system, &count);
        if (std::find(bodies, bodies + count, part) == bodies + count)
            hkpPhysicsSystem_AddRigidBody(system, part);
        const uint8_t bodyMotion = HavokEntity_MotionType(body);
        if (bodyMotion == 6 || bodyMotion == 7)
        {
            const float strength = HavokUFloat8_Value(point.contactProperties->maxImpulse) * -0.2f;
            const Vec4& normal = point.contactPoint->normal;
            const Vec4 impulse{normal.x * strength, normal.y * strength, normal.z * strength, normal.w * strength};
            hkpEntity_Activate(part);
            HavokMotion_ApplyPointImpulse(HavokEntity_Motion(part), &impulse, &point.contactPoint->position);
        }
        TakeItem(entry, itemIndex);
        BreakOffPartsRegistry_BreakOffHeldParts(this, part, entry, keys, system);
        if (brokenPartCount == (brokenPartCapacity & kHavokArrayCapacityMask))
            hkArrayUtil__reserveMore(&brokenParts, sizeof(BrokenOffPart));
        brokenParts[brokenPartCount++] = BrokenOffPart{body, static_cast<int32_t>(key), part};
        AppendKeys(keys, item);
    }
    if (!keys->empty())
    {
        const int32_t type = HavokShape_Type(HavokEntity_Shape(body));
        if (type == 10 || type == 11)
            hkpBreakOffPartsUtil_DisableShapeKeys(body, keys->data(), static_cast<int32_t>(keys->size()));
    }
    return 0;
}

// 0x8233D748. Puts each entry's part bodies that left the hkpWorld back in it, then hands their shape keys to
// hkpBreakOffPartsUtil_DisableShapeKeys when the entry body's shape is type 10 or 11.
void BreakOffPartsRegistry_ReleaseAllParts(BreakOffPartsRegistry* bodies, GameWorld* world)
{
    void* const hkWorld = world->physics.havokWorld;
    for (int32_t i = 0; i < bodies->breakableCount; ++i)
    {
        BreakOffBody& entry = bodies->breakables[i];
        if (!entry.body)
            continue;
        std::vector<uint32_t> keys;
        for (int32_t j = 0; j < entry.parts.size; ++j)
        {
            BreakOffPart& item = static_cast<BreakOffPart*>(entry.parts.data)[j];
            const uint32_t* const itemKeys = static_cast<const uint32_t*>(item.shapeKeys.data);
            keys.insert(keys.end(), itemKeys, itemKeys + item.shapeKeys.size);
            if (!HavokEntity_World(item.body))
                hkpWorld_AddEntity(hkWorld, item.body, 1);
        }
        if (keys.empty())
            continue;
        const int32_t type = HavokShape_Type(HavokEntity_Shape(entry.body));
        if (type == 10 || type == 11)
            hkpBreakOffPartsUtil_DisableShapeKeys(entry.body, keys.data(), static_cast<int32_t>(keys.size()));
    }
}

// 0x82327E48. Takes the particle's body out of the world once.
void Particle_RemoveRigidBody(GameWorld* world, Particle* particle)
{
    if (!particle->body || particle->isBodyRemoved)
        return;
    particle->isBodyRemoved = 1;
    WorldPhysics_RemoveBody(&world->physics, world, particle->body, 1);
    hkReferencedObject_removeReference(particle->body);
    particle->body = nullptr;
}

// 0x82327DE0. Puts the particle at the front of the free list.
void ParticleEmitter_FreeParticle(ParticleEmitter* emitter, Particle* particle)
{
    particle->nextFree = emitter->firstFree;
    emitter->firstFree = static_cast<uint16_t>(particle - emitter->Particles());
    if (particle->body)
        Particle_RemoveRigidBody(emitter->manager->world, particle);
    --emitter->usedCount;
}

// 0x8232BC38. Frees the particles on the body, or on any body when it's null; idle ones only lose the body.
void ParticleEmitters_FreeParticlesWithBody(ParticleManager* emitters, void* body)
{
    for (ParticleEmitterTable* const table : emitters->tables)
    {
        GameWorld* const world = emitters->world;
        for (int32_t i = 0; i < table->count; ++i)
        {
            ParticleEmitter* const emitter = table->entries[i];
            if (!emitter || emitter->capacity <= 0)
                continue;
            for (uint16_t j = 0; j < emitter->capacity; ++j)
            {
                Particle* const particle = &emitter->Particles()[j];
                if (!particle->body || (body && particle->body != body))
                    continue;
                if (particle->nextFree == kParticleInUse)
                    ParticleEmitter_FreeParticle(emitter, particle);
                else
                    Particle_RemoveRigidBody(world, particle);
            }
        }
    }
}

// 0x822B0A68. A vehicle (type 267) also moves the lights of each of its blocks.
void avatar_UpdateModelLightTransforms(Entity* entity)
{
    if (entity->model)
        ModelLights_SetTransform(&reinterpret_cast<ModelInstance*>(entity->model)->effects, &entity->transform);
    if (entity->type != 267)
        return;
    for (VehicleBlockEntry* entry = entity->blocks; entry < entity->blocksEnd; ++entry)
    {
        if (VehicleBlock* const block = entry->block)
        {
            const Matrix44 transform = block->transform;
            ModelLights_SetTransform(&block->model->effects, &transform);
        }
    }
}

// 0x82395370. Walks the entity tree; the original inlines avatar_UpdateModelLightTransforms.
void EntityNode_UpdateTreeModelLights(EntityNode* node, GameWorld* world)
{
    while (node)
    {
        EntityNode* const next = node->nextSibling;
        Entity* const entity = Entity_FromNode(node);
        if (!entity->removalLink.prev)
            avatar_UpdateModelLightTransforms(entity);
        if (node->firstChild)
            EntityNode_UpdateTreeModelLights(node->firstChild, world);
        node = next;
    }
}

// 0x82223D10. Stores (target - the body's linear velocity, +0x1A0) / time as contactListener's acceleration, then sets
// that velocity to target.
void hkpCharacterRigidBody_setLinearVelocity(HavokCharacterRigidBody* body, const Vec4* target, float time)
{
    const Vec4 current = HavokRigidBody_LinearVelocity(body->rigidBody);
    const float s = 1.0f / time;
    body->contactListener->acceleration = Vec4{(target->x - current.x) * s, (target->y - current.y) * s, (target->z - current.z) * s,
                              (target->w - current.w) * s};
    hkpRigidBody_setLinearVelocity(body->rigidBody, target);
}

// 0x82394418. Walks the entity tree: each entity's StepAfterPhysics, then its grid entry moves when its world box has.
void EntityNode_LateStepTree(EntityNode* node, GameWorld* world)
{
    const auto withinBound = [](const Vec4& a, const Vec4& b) {
        constexpr float kBound = 0x1.AD7F2Ap-23f; // 0x82109B24
        const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
        return dx >= -kBound && dx <= kBound && dy >= -kBound && dy <= kBound && dz >= -kBound && dz <= kBound;
    };
    while (node)
    {
        EntityNode* const next = node->nextSibling;
        Entity* const entity = Entity_FromNode(node);
        if (!entity->removalLink.prev)
        {
            reinterpret_cast<WorldActorObject*>(entity)->StepAfterPhysics(world);
            if (!entity->gridEntry.skipsAutoUpdate && !entity->keepsGridBox)
            {
                Vec4 min;
                Vec4 max;
                avatar_GetWorldAabb(entity, &min, &max);
                if (!withinBound(min, entity->worldBoxMin) || !withinBound(max, entity->worldBoxMax))
                {
                    entity->worldBoxMin = min;
                    entity->worldBoxMax = max;
                    entity->gridEntry.min = min;
                    entity->gridEntry.max = max;
                    // The Xbox reads the entity's world here.
                    auto* const owner = reinterpret_cast<GameWorld*>(entity->world);
                    ObjectGrid_UpdateEntry(&owner->objectGrid, &entity->gridEntry);
                }
            }
        }
        if (node->firstChild)
            EntityNode_LateStepTree(node->firstChild, world);
        node = next;
    }
}

// 0x824FEC30. A player value's end entry: online unpacked from the game object, offline from its scores. The Xbox
// hands it the level's 0x1B60; offline it tests placedPlayers's words against their own indices, not the value.
void WorldLevel_GetPlayerResult(WorldLevel* level, int32_t value, bool* has, int32_t* place,
                                     int32_t* score, int32_t* pair, float* time, bool* hasFinished, bool* isInRound)
{
    bool found = false;
    if (level->gameId)
    {
        if (g_isOnline)
        {
            const Profile* const player = level->players[value].profile;
            if (level->playerScores[value].isPlaying && player && !(player->isLocal && player->isAI) && level->netGame)
            {
                LevelGameObject_ReadPlayerResult(&LevelGameFields(level->netGame)->playerResults[value], &found, place, score, pair,
                                         time, hasFinished, isInRound);
            }
        }
        else if (value < level->playerCount && Session_FindPlayerByValue(value) && level->playerEntities &&
                 level->playerEntities[value] && Entity_IsLocalHumanPlayer(level->playerEntities[value]))
        {
            bool matched = false;
            for (int32_t i = 0; i < 8; ++i)
            {
                if (level->placedPlayers[i] == i)
                {
                    matched = true;
                    break;
                }
            }
            if (matched)
            {
                const ChallengePlayerScores& scores = level->playerScores[value];
                *score = scores.score;
                *time = scores.time;
                *place = scores.place;
                *hasFinished = true;
                *isInRound = true;
                found = true;
            }
        }
    }
    *has = found;
}

// 0x825014D8. State 10: online, takes out both cameras, then releases the transition hold it took. Once the
// transition is idle it moves to state 11, and online stops the level script's recording and starts it again.
void LevelGame_StepTransitionIn(WorldLevel* level)
{
    if (g_isOnline)
    {
        for (auto& entry : level->stillCameras)
        {
            if (entry.isAdded)
            {
                CameraSystem_RemoveCamera(&entry.camera);
                entry.isAdded = 0;
            }
        }
    }
    if (level->hasTransitionHold)
    {
        if (--g_transitionHolds == 0)
            Transitions_RestoreAfterHold();
        level->hasTransitionHold = 0;
        return;
    }
    if (!Transitions_IsIdle())
        return;
    if (g_isOnline && SlaveParty_IsHosting() && level->netGame)
        LevelGameObject_ScheduleStart(level->netGame);
    if (level->gameState == 11)
        return;
    level->gameState = 11;
    if (g_finishedGameReplay)
    {
        Mem_Free(g_finishedGameReplay);
        g_finishedGameReplay = nullptr;
    }
    if (g_isOnline)
    {
        if (LevelScript* const script = Level_CurrentScript())
        {
            LevelScript_ReleaseRecording(script);
            LevelScript_OnLoaded(script);
        }
    }
}

// 0x82503770. State 15: stops recording two seconds of world time after recordingEndTime, and offline marks the player
// entities; once playersDone is set for all it moves to state 20. The Xbox hands it the level's 0x1B60.
void LevelGame_StepWaitForPlayersDone(WorldLevel* level)
{
    GameWorld* const world = level->world;
    if (world->clock.replayTime - level->recordingEndTime > 2.0f)
    {
        LevelScript_StopRecording(&world->level->script);
        level->recordingEndTime = 99999.0f;
    }
    int32_t all = 1;
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        const uint32_t value = Session_LookupPlayerValue(g_session.players[i]);
        if (!g_isOnline && level->showsEndCountdown)
        {
            Entity* const entity = level->playerEntities[value];
            if (Entity_IsLocalHumanPlayer(entity))
                entity->camera->requestedMode = 14;
        }
        all &= level->playersDone[value];
    }
    if (!all || level->gameState == 20)
        return;
    level->gameState = 20;
    LevelScript_StopRecording(&world->level->script);
}

// 0x82507EF8. State 19: like state 15, but waits on endCountdownDone of every players entry with endCountdownShown,
// then hides both local players' finish positions. The Xbox hands it the level's 0x1B60.
void LevelGame_StepWaitForEndCountdowns(WorldLevel* level)
{
    const auto script = [level]() -> LevelScript* {
        GameWorld* const world =
            level->world ? level->world : (g_currentWorldSlot ? g_currentWorldSlot->world : nullptr);
        return world ? &world->level->script : nullptr;
    };
    if (level->world->clock.replayTime - level->recordingEndTime > 2.0f)
    {
        LevelScript_StopRecording(script());
        level->recordingEndTime = 99999.0f;
    }
    bool all = true;
    for (const ChallengePlayer& entry : level->players)
    {
        if (entry.endCountdownShown)
            all = all && entry.endCountdownDone;
    }
    if (!all)
        return;
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
            IngameView_HideFinishPositions(player);
    }
    if (level->gameState == 20)
        return;
    level->gameState = 20;
    LevelScript_StopRecording(script());
}

// 0x824FCE00. State 5: each taking-part player with no entity is spawned at the type 4 element whose spawnId is its
// value (online none matches), and its score block keeps the start. The Xbox hands it the level's 0x1B60.
void LevelGame_SpawnPlayers(WorldLevel* level)
{
    constexpr uint16_t kElementPlayerSpawn = 4;
    GameWorld* const world = level->world;
    LevelElementLists* const lists = world->elementLists;
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        Profile* const player = g_session.players[i];
        const uint32_t value = Session_LookupPlayerValue(player);
        if (g_isOnline)
        {
            MultiplayerObject* const net = NetPlayer_FindBySlot(static_cast<int32_t>(value));
            if (net && static_cast<uint8_t>(PlayerFields(net)->isAi()->GetLocalValue()))
                continue;
        }
        if (player && !player->isAI && static_cast<uint32_t>(player->padIndex) < 4 &&
            world->players[player->padIndex].entity)
            continue;
        uint16_t id = LevelElements_FindIdByType(lists, kElementPlayerSpawn, false, 0, false);
        while (id)
        {
            if (!g_isOnline &&
                static_cast<uint32_t>(static_cast<LevelElementPlayerSpawn*>(LevelElements_FindById(lists, id))->spawnId) == value)
                break;
            id = LevelElements_FindNextIdByType(lists, id, kElementPlayerSpawn, false, 0);
        }
        if (!id)
            continue;
        Vec4 position;
        float angles[4];
        LevelElements_GetPosition(lists, id, &position);
        LevelElements_GetAngles(lists, id, angles);
        auto* const entity = reinterpret_cast<Entity*>(World_SpawnPlayerActor(world, &position, angles));
        if (!entity)
            continue;
        level->playerEntities[value] = entity;
        ChallengePlayerScores& scores = level->playerScores[value];
        scores.hadEntity = 1;
        scores.startPosition = entity->position;
        scores.startEnclosedArea = entity->area;
        scores.finishWait = 0.0f;
        Entity_GetWorldAngles(entity, scores.startAngles);
    }
}

// 0x82500648. State 2: begins the transition, then once loading moves to state 3 online or 4 offline. The Xbox hands
// it the level's 0x1B60.
void LevelGame_StepBeginTransition(WorldLevel* level)
{
    if (!level->hasTransitionHold)
    {
        Transitions_Begin(g_isOnline != 0, 0);
        level->hasTransitionHold = 1;
        return;
    }
    if (!Game_IsLoading())
        return;
    if (g_isOnline)
    {
        level->nextState = 4;
        level->gameState = 3;
    }
    else
    {
        level->gameState = 4;
    }
}

// 0x825006F0. State 3: makes the level's game object once g_makesNetObjects and SlaveParty_IsHosting allow it. The
// Xbox hands it the level's 0x1B60.
void LevelGame_CreateNetGame(WorldLevel* level)
{
    if (!g_makesNetObjects || !SlaveParty_IsHosting() || level->netGame)
        return;
    void* const block = Mem_Alloc(sizeof(LevelGameObject));
    level->netGame = block ? new (block) LevelGameObject(level) : nullptr;
    NetObj_SendCreateToAll(level->netGame);
}

namespace
{
// The game's world's script: the game's own world, else the active one; null without either.
LevelScript* GameWorldScript(const WorldLevel* level)
{
    GameWorld* world = level->world;
    if (!world)
        world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    return world ? &world->level->script : nullptr;
}

void ReloadScript(LevelScript* script)
{
    LevelScript_ReleaseRecording(script);
    LevelScript_OnLoaded(script);
}
} // namespace

// 0x824FEDD8. Moves the multiplayer game to the state and runs what entering it does; the Xbox hands it the
// level's 0x1B60 and reads the world's clock at 14 and 19 before checking the world.
void LevelGame_SetState(WorldLevel* level, uint32_t state)
{
    if (level->gameState == static_cast<int32_t>(state))
        return;
    level->gameState = static_cast<int32_t>(state);
    switch (state)
    {
    case 0:
    {
        level->playerCount = 0;
        for (int i = 0; i < 8; ++i)
        {
            level->playerSides[i] = -1;
            level->playersInRound[i] = 1;
        }
        level->sessionPlayerCount = 0;
        level->gameId = 0;
        level->gameRef = 0;
        LevelScript* const script = Level_CurrentScript();
        if (script && !g_isOnline)
            ReloadScript(script);
        break;
    }
    case 2:
        if (LevelScript* const script = Level_CurrentScript())
            LevelScript_ReleaseRecording(script);
        break;
    case 11:
        if (g_finishedGameReplay)
        {
            Mem_Free(g_finishedGameReplay);
            g_finishedGameReplay = nullptr;
        }
        if (!g_isOnline)
            break;
        [[fallthrough]];
    case 13:
        if (LevelScript* const script = Level_CurrentScript())
            ReloadScript(script);
        break;
    case 14:
    case 19:
    {
        level->recordingEndTime = level->world->clock.replayTime;
        LevelScript* script = GameWorldScript(level);
        if (!script)
            script = Level_CurrentScript();
        if (script && script->isRecording && !script->isReplay)
            script->wantsScreenGrab = 1;
        break;
    }
    case 18:
        for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
        {
            Entity* const vehicle = level->players[Session_LookupPlayerValue(g_session.players[i])].vehicle;
            vehicle->hasNewTarget = 0;
            vehicle->stopsActuator = 1;
            vehicle->holdsTarget = 0;
            vehicle->targetForceScale = Vec4{1.0f, 1.0f, 1.0f, 1.0f};
        }
        break;
    case 20:
        LevelScript_StopRecording(GameWorldScript(level));
        break;
    default:
        break;
    }
}

// 0x82500780. State 4, then on to state 5; online with the world's slot at 1 it frees the results block. The Xbox
// uses the start record unchecked and hands it the level's 0x1B60.
void LevelGame_StepPrepareLevel(WorldLevel* level)
{
    constexpr int32_t kLoaded = 1;
    constexpr int32_t kNotFound = 2;
    const ChallengeGameRecord* record = level->gameRecords;
    while (record && record->type && record->type != 1)
        record = reinterpret_cast<const ChallengeGameRecord*>(reinterpret_cast<const uint8_t*>(record) +
                                                                   record->size);
    if (record && record->type != 1)
        record = nullptr;
    if (!record->holdsGroupsAtCountdown && level->holdsWorldGroups)
    {
        EntityGroupPauses_HoldOrRelease(&level->world->holds, 0xFFFF, 1);
        level->holdsWorldGroups = 0;
    }
    if (!g_isOnline && !level->needsGroupReset)
        World_RemoveLocalVehicles(level->world, nullptr, 0);
    if (g_isOnline)
    {
        int32_t state = kNotFound;
        for (const WorldSlot& slot : g_worldSlots)
        {
            if (slot.world == level->world)
            {
                state = static_cast<int32_t>(slot.sceneId);
                break;
            }
        }
        if (state == kLoaded)
        {
            MultiplayerResultsState* const prompts = MultiplayerResults_Get();
            delete prompts->gameResults;
            prompts->gameResults = nullptr;
            if (prompts->isSeries)
                ++prompts->seriesResults->currentRound;
        }
    }
    if (level->gameState != 5)
        level->gameState = 5;
}

// 0x82503978. State 20: begins the transition, then counts leaveDelay down by the world's scaled frame time while its
// clock runs, then moves to state 21 once loading. The Xbox hands it the level's 0x1B60.
void LevelGame_StepTransitionOut(WorldLevel* level)
{
    if (!level->hasTransitionHold)
    {
        Transitions_Begin(0, 0);
        level->hasTransitionHold = 1;
        return;
    }
    // The Xbox waits all of it, behind a wall that has long covered the screen; the machines of a network game agree on it.
    if (level->leaveDelay > 0.0f && (g_isOnline || !Game_IsLoading()))
    {
        const WorldClock& clock = level->world->clock;
        level->leaveDelay -= clock.stopTime <= 0.0f ? clock.timeScale * g_frameTime : 0.0f;
    }
    else if (Game_IsLoading())
    {
        level->gameState = 21;
    }
}

// 0x82503E90. State 17: plays the first type 1 record's movie, if it has one, then finishes the game once the movie
// is done. The Xbox hands it the level's 0x1B60.
void LevelGame_StepEndMovie(WorldLevel* level)
{
    if (!level->movieStarted)
    {
        const ChallengeGameRecord* record = level->gameRecords;
        while (record && record->type && record->type != 1)
            record = reinterpret_cast<const ChallengeGameRecord*>(reinterpret_cast<const uint8_t*>(record) +
                                                                       record->size);
        if (record && record->type != 1)
            record = nullptr;
        if (record && record->movieId)
        {
            World_PlayMovie(level->world, &record->movieId, 0, false);
            World_StartMoviePlayback(level->world, 0, 1);
            level->movieStarted = 1;
            return;
        }
        LevelGame_TearDown(level);
        return;
    }
    const WorldMovie& movie = level->world->movie;
    if (movie.movie && movie.state == 5)
    {
        World_StopMovie(level->world);
        LevelGame_TearDown(level);
    }
}

// 0x82503B98. State 22: releases the transition hold it took, then once the transition is idle moves on: offline to
// state 16 with playsResultDialog set or the finish without, online to state 23. The Xbox hands it the level's 0x1B60.
void LevelGame_StepEndTransitionIn(WorldLevel* level)
{
    if (level->hasTransitionHold)
    {
        if (--g_transitionHolds == 0)
            Transitions_RestoreAfterHold();
        level->hasTransitionHold = 0;
        return;
    }
    const bool online = g_isOnline != 0;
    if (online && !Transitions_IsIdle())
        return;
    if (!online)
    {
        if (!level->playsResultDialog)
        {
            LevelGame_TearDown(level);
            return;
        }
        level->gameState = 16;
        return;
    }
    level->gameState = 23;
}

// 0x821BD590. Steps the level's multiplayer game: places each player's camera while g_isOnline is set in states
// 6 to 17, then runs the state. The Xbox hands it the level's 0x1B60.
void LevelGame_Step(WorldLevel* level)
{
    constexpr int32_t kObjMsgBanjoChallengeFullyInitialised = 249;
    if (level->netGame)
        LevelGameObject_Update(level->netGame);
    const int32_t state = level->gameState;
    const bool online = g_isOnline != 0;
    if (online && state >= 6 && state < 18)
    {
        for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
        {
            Profile* const player = g_session.players[i];
            if (!player)
                continue;
            ChallengePlayer& entry = level->players[Session_LookupPlayerValue(player)];
            if (entry.vehicle)
                Vehicle_HoldAt(entry.vehicle, entry.position, entry.angles);
        }
    }

    switch (state)
    {
    case 1:
        LevelGame_StepWaitForPlayersReady(level);
        break;
    case 2:
        LevelGame_StepBeginTransition(level);
        break;
    case 3:
        LevelGame_CreateNetGame(level);
        if (level->netGame)
            LevelGame_SetState(level, level->nextState);
        break;
    case 4:
        LevelGame_StepPrepareLevel(level);
        break;
    case 5:
        LevelGame_SpawnPlayers(level);
        level->gameState = 6;
        break;
    case 6:
    {
        // The Xbox reads 0x80 and 0x84 from null when no type 1 record comes before a type 0 one.
        const ChallengeGameRecord* record = level->gameRecords;
        while (record && record->type != 1)
        {
            record = record->type ? reinterpret_cast<const ChallengeGameRecord*>(
                                         reinterpret_cast<const uint8_t*>(record) + record->size)
                                   : nullptr;
        }
        if (!record)
            std::abort();
        LevelGame_SpawnPlayerVehicles(level, record->seatsPlayerInVehicle != 0 || record->playerElementId != 0);
        level->gameState = 7;
        break;
    }
    case 7:
        LevelGame_StepInitialiseObjects(level);
        break;
    case 8:
        if (online)
        {
            level->netGame->isLevelReady = 1;
            if (LevelGameObject_GetLoadState(level->netGame) != 3)
                break;
        }
        level->gameState = 9;
        break;
    case 9:
    {
        LevelGame_SetUpObjectives(level, 0);
        WorldMessage message;
        WorldMessage_Init(&message, kObjMsgBanjoChallengeFullyInitialised);
        World_SendToObjects(level->world, &message);
        WorldMessages_Post(level->world, &message);
        level->world->environment->challengeStarted = 1;
        level->isRestarting = 0;
        level->gameState = 10;
        break;
    }
    case 10:
        LevelGame_StepTransitionIn(level);
        break;
    case 11:
        LevelGame_StepBeginStartCountdown(level);
        break;
    case 13:
        LevelGame_StepPlaying(level);
        break;
    case 14:
        LevelGame_StepGiveResults(level);
        break;
    case 15:
        LevelGame_StepWaitForPlayersDone(level);
        break;
    case 16:
        LevelGame_StepResultDialog(level);
        break;
    case 17:
        LevelGame_StepEndMovie(level);
        break;
    case 18:
        LevelGame_StepPlayingOnline(level);
        break;
    case 19:
        LevelGame_StepWaitForEndCountdowns(level);
        break;
    case 20:
        LevelGame_StepTransitionOut(level);
        break;
    case 21:
        WorldLevel_EndGameAndGivePrize(level);
        break;
    case 22:
        LevelGame_StepEndTransitionIn(level);
        break;
    case 23:
    {
        bool finish = true;
        if (SlaveParty_IsHosting())
        {
            finish = LevelGameObject_GetLoadState(level->netGame) == 5;
            if (finish)
                MultiplayerSession_SetMatchOver(g_slaveParty);
        }
        if (finish)
        {
            LevelGame_RecordOnlineResults(level);
            LevelGame_TearDown(level);
        }
        break;
    }
    default:
        break;
    }
}

// 0x822683B0. Turns each part about its axis by its rate times the world clock, wrapped to a turn.
void TurningParts_Update(TurningParts* block)
{
    constexpr float kInvTwoPi = 0.15915494f;      // flt_82109928
    constexpr double kJustUnderHalf = 0.49999999; // dbl_82109918
    constexpr double kTwoPi = 6.2831854820251465; // dbl_82109930
    GameWorld* const world = block->world;
    const float time = world->clock.time;
    for (auto* entry = InlineArray_Begin<TurningPart>(block->parts);
         entry < InlineArray_End<TurningPart>(block->parts); ++entry)
    {
        const float turns = entry->turnRate * time * kInvTwoPi;
        const float whole = static_cast<float>(std::nearbyint(static_cast<double>(turns) - kJustUnderHalf));
        const float angle = static_cast<float>((static_cast<double>(turns) - whole) * kTwoPi);
        Matrix44 turn;
        if (entry->axis == 0)
            Matrix44_SetRotationX(&turn, angle);
        else if (entry->axis == 1)
            Matrix44_SetRotationY(&turn, angle);
        else
            turn = *Matrix44_RotationZ(&turn, angle);

        auto* const bones = static_cast<EntityBones*>(entry->boneModel->boneSlots[world->frameIndex]);
        if (bones)
        {
            EntityBones_SetMatrix(bones, entry->bone, turn);
            if (entry->attachedModel)
                ModelAttachments_Reset(entry->attachedModel, &turn, true, world->bufferIndex);
        }
        else
        {
            ModelAttachments_PlaceFrame(entry->frameModel, &turn, entry->frame, entry->afterTurn, world->bufferIndex);
        }
    }
}

namespace
{
constexpr uint32_t kAttachmentFlagged = 0x80000000u;
constexpr int32_t kQueuedMotor = 0;
constexpr int32_t kQueuedTurn = 1;

// The searches 82397840 and 82397758 run: under the avatar's model and the world's first sky model.
void QueueTurns(TurningParts* block, const AssetId* id, float value, uint32_t bone, uint32_t axis)
{
    auto* const avatar = static_cast<Entity*>(block->world->background);
    if (avatar && avatar->model)
        TurningParts_AddMatchingAttachments(block, reinterpret_cast<ModelInstance*>(avatar->model), id, value, bone, axis, nullptr);
    if (ModelInstance* const model = block->world->skyModels->models[0].model)
        TurningParts_AddMatchingAttachments(block, model, id, value, bone, axis, nullptr);
}
} // namespace

// 0x82397C70. Flags the attachment and every one under it.
void ModelInstanceAttachment_MarkTreeTurning(ModelInstanceAttachment* attachment)
{
    attachment->flags |= kAttachmentFlagged;
    if (ModelInstance* const instance = attachment->instance)
    {
        for (int32_t i = 0; i < instance->attachmentCount; ++i)
            ModelInstanceAttachment_MarkTreeTurning(&instance->attachments[i]);
    }
}

// 0x82397900. Queues a turning entry for each attachment under the instance made from the asset, flagging it and all
// under it. The Xbox doesn't check the attachments' instances.
void TurningParts_AddMatchingAttachments(TurningParts* block, ModelInstance* instance, const AssetId* id, float value,
                         uint32_t bone, uint32_t axis, const Matrix44* postMatrix)
{
    if (!instance)
        return;
    const int32_t count = instance->attachmentCount;
    for (int32_t i = 0; i < count; ++i)
    {
        ModelInstanceAttachment* const attachment = &instance->attachments[i];
        ModelInstance* const child = attachment->instance;
        if (Movie_SameAsset(id, &child->assetId))
        {
            auto* const entry = static_cast<TurningPart*>(InlineArray_Push(&block->parts));
            entry->turnRate = value;
            entry->boneModel = child;
            entry->frameModel = instance;
            entry->frame = i;
            entry->bone = static_cast<int32_t>(bone);
            entry->axis = axis;
            entry->afterTurn = postMatrix;
            entry->attachedModel = child->attachmentCount > 0 ? child : nullptr;
            ModelInstanceAttachment_MarkTreeTurning(attachment);
        }
        TurningParts_AddMatchingAttachments(block, child, id, value, bone, axis, attachment->firstFrame);
    }
}

// 0x82397840
void TurningParts_TurnModel(TurningParts* block, const AssetId* id, float value, uint32_t bone,
                                         uint32_t axis, bool immediately)
{
    if (immediately)
    {
        QueueTurns(block, id, value, bone, axis);
        return;
    }
    auto* const item = static_cast<QueuedPartMotion*>(InlineArray_Push(&block->queuedMotions));
    item->kind = kQueuedTurn;
    item->assetId = *id;
    item->speed = value;
    item->bone = bone;
    item->axis = axis;
}

// 0x82397758. Runs the items on the block's queuedMotions, then frees them.
void TurningParts_RunQueuedMotions(TurningParts* block, GameWorld* world)
{
    auto* const end = InlineArray_End<QueuedPartMotion>(block->queuedMotions);
    for (auto* item = InlineArray_Begin<QueuedPartMotion>(block->queuedMotions); item < end; ++item)
    {
        if (item->kind == kQueuedMotor)
            World_ApplyVelocityMotorToNamedConstraints(world, item->constraintName, item->speed, item->motorForce);
        else if (item->kind == kQueuedTurn)
            QueueTurns(block, &item->assetId, item->speed, item->bone, item->axis);
    }
    InlineArray_Free(&block->queuedMotions);
}

// 0x82397A28. Gives each limited hinge on the avatar's bodies with the name's id a velocity motor, taking the
// constraint out of the hkpWorld and putting it back around the change.
void World_ApplyVelocityMotorToNamedConstraints(GameWorld* world, const char* name, float targetVelocity, float maxForce)
{
    constexpr int32_t kLimitedHinge = 2;
    constexpr float kForceScale = 1000000.0f; // flt_82109988
    constexpr float kTau = 0.8f;              // flt_82108A34
    constexpr float kMinAngle = -1.0e14f;     // flt_82109998
    constexpr float kMaxAngle = 1.0e14f;      // flt_8210999C
    constexpr int32_t kDeactivatorType = 1;

    InlineArray parts;
    InlineArray_Init(&parts, sizeof(MovingPart*), 0, 0); // 4 bytes on the Xbox
    auto* const avatar = static_cast<Entity*>(world->background);
    const AssetId id = AssetId_FromName(name, 0);
    for (MovingPart* part = avatar->movingParts; part < avatar->movingPartsEnd; ++part)
    {
        if (part->attachmentNameId == id)
            *static_cast<MovingPart**>(InlineArray_Push(&parts)) = part;
    }

    auto** const end = InlineArray_End<MovingPart*>(parts);
    for (auto** it = InlineArray_Begin<MovingPart*>(parts); it < end; ++it)
    {
        void* const body = (*it)->body;
        const int32_t count = hkpEntity_GetNumConstraints(body);
        for (int32_t i = 0; i < count; ++i)
        {
            void* const constraint = hkpEntity_GetConstraint(body, i);
            void* const data = HavokConstraint_Data(constraint);
            if (HavokConstraintData_Type(data) != kLimitedHinge)
                continue;
            if (HavokEntity_World(body))
            {
                int32_t result;
                hkpWorld_RemoveConstraint(&result, t_threadContext.world, constraint);
            }
            const float force = maxForce * kForceScale;
            void* const motor = HavokVelocityMotor_New(-force, force, kTau, targetVelocity);
            HavokLimitedHinge_SetAngleLimits(data, kMinAngle, kMaxAngle);
            hkpLimitedHingeConstraintData_SetMotor(data, motor);
            hkReferencedObject_removeReference(motor);
            hkpRigidBody_SetDeactivatorType(body, kDeactivatorType);
            hkpWorld_AddConstraint(t_threadContext.world, constraint);
            hkpLimitedHingeConstraintData_SetMotorEnabled(data, constraint, true);
            hkpEntity_ActivateOrQueue(body);
        }
    }
    InlineArray_Free(&parts);
}

// 0x823849B8. The params' world is set before the object is made; the copy is freed after.
Object* World_CreateObjectFromParams(const AssetId* id, GameWorld* world)
{
    ObjCreateParams* const params = Asset_AllocCopy(id);
    if (!params)
        return nullptr;
    params->worldAddress = Caff_Address(world);
    Object* const object = Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr);
    Mem_Free(params);
    return object;
}

// 0x822ADD10. Takes the entity's bodies that belong to the attachment out of their hkpWorld.
void avatar_RemovePhysicsPartsById(Entity* entity, const ModelInstanceAttachment* attachment)
{
    int32_t result;
    for (EntityBodyPart* part = entity->bodyParts; part < entity->bodyPartsEnd; ++part)
    {
        if (part->attachment == attachment && part->body && HavokEntity_World(part->body))
            hkpWorld_RemoveEntity(&result, HavokEntity_World(part->body), part->body);
    }
    for (MovingPart* part = entity->movingParts; part < entity->movingPartsEnd; ++part)
    {
        if (part->attachment == attachment && part->body && HavokEntity_World(part->body))
            hkpWorld_RemoveEntity(&result, HavokEntity_World(part->body), part->body);
    }
}

// 0x823A8DB8. Sets parameter 5 of each of the model's effects with the name, then parameter 7 to unk while it's above
// 0, else hands the effect to Effect_Activate. Only while the world has an effect manager.
void ModelEffects_StartByName(GameWorld* world, ModelInstance* model, const char* name, float unk)
{
    constexpr int32_t kParamRestart = 5;
    constexpr int32_t kParamDuration = 7;
    if (!world->effectManager)
        return;
    for (EffectInstance* effect = LocatorList_FindInstanceByName(&model->effects, name); effect;)
    {
        effect->SetParameter(kParamRestart, 0);
        if (unk > 0.0f)
            effect->SetParameter(kParamDuration, std::bit_cast<uint32_t>(unk));
        else
            Effect_Activate(effect->ownerEffect);
        Effect* const next = LocatorList_FindNextByName(&model->effects, name, effect->ownerEffect);
        effect = next ? next->instance : nullptr;
    }
}

// 0x821CFAE8. Spins the entries' angles, wrapped to half a turn either way, and updates their models; the fog's
// skyMarksStencil says whether any entry has its marksStencil set.
void SkyModels_Update(SkyModels* block)
{
    constexpr float kInvTwoPi = 0.15915494f;      // flt_82109928
    constexpr double kTwoPi = 6.2831854820251465; // dbl_82109930
    int32_t any = 0;
    if (block->models[0].model)
    {
        const float dt = WorldFrameTime(block->world);
        for (SkyModel& entry : block->models)
        {
            if (entry.isSpinning)
            {
                for (int i = 0; i < 3; ++i)
                    entry.angles[i] = entry.spinRates[i] * dt + entry.angles[i];
                for (float& angle : entry.angles)
                {
                    const float turns = angle * kInvTwoPi;
                    const float whole = static_cast<float>(std::nearbyint(turns));
                    angle = static_cast<float>((static_cast<double>(turns) - whole) * kTwoPi);
                }
            }
            if (entry.model)
            {
                GameWorld* const world = block->world;
                ModelInstance_Update(entry.model, Matrix4_GetIdentity(), world->frameIndex, WorldFrameTime(world));
            }
            if (entry.marksStencil)
                any = 1;
        }
    }
    if (FxFog* const fog = block->world->fog)
        fog->skyMarksStencil = any;
}

namespace
{
constexpr D3DVertexElement kFxFogElements[] = {
    {0, 0, 0x1A23A6, 0, 0, 0, 0},      // a FLOAT4 position
    {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0}, // D3DDECL_END
};

void* LoadNamed(const char* name, AssetId* id)
{
    NamedAssets_Find(name, id);
    return Asset_Get(id, 0);
}

D3DPixelShader* CreateNamedPixelShader(const char* name)
{
    AssetId id;
    void* const asset = LoadNamed(name, &id);
    D3DPixelShader* const shader = D3DDevice_CreatePixelShader(asset);
    Asset_Release(asset);
    return shader;
}
} // namespace

// 0x8231DE60. Makes the world's fog shaders and water textures.
FxFog* FxFog_Create(GameWorld* world)
{
    auto* const fog = static_cast<FxFog*>(Mem_AllocZeroed(sizeof(FxFog)));
    AssetId pixelId;
    AssetId vertexId;
    NamedAssets_Find("fxFogPixelShader", &pixelId);
    NamedAssets_Find("fxFogVertexShader", &vertexId);
    void* asset = Asset_Get(&vertexId, 0);
    fog->vertexShader = D3DDevice_CreateVertexShader(asset);
    Asset_Release(asset);
    asset = Asset_Get(&pixelId, 0);
    fog->pixelShader = D3DDevice_CreatePixelShader(asset);
    Asset_Release(asset);
    fog->desaturateShader = CreateNamedPixelShader("fxFogDesatPixelShader");
    fog->desaturateStencilShader = CreateNamedPixelShader("fxFogDesatStencilPixelShader");
    fog->waterEffectsShader = CreateNamedPixelShader("fxFogWaterEffectsPixelShader");
    fog->waterTransitionShader = CreateNamedPixelShader("fxFogWaterEffectsTransitionPixelShader");

    const uint32_t strides[1] = {16};
    D3DVertexDeclaration* const declaration = D3DDevice_CreateVertexDeclaration(kFxFogElements);
    D3DVertexShader_Bind(fog->vertexShader, declaration, strides);
    D3DResource_Release(declaration);

    AssetId id;
    fog->perturbationAsset = static_cast<const TextureAsset*>(LoadNamed("fxFogWaterPerturbationTexture", &id));
    TextureResource_D3DTexture(fog->perturbationAsset, &fog->perturbationTexture);
    void* const caustics = LoadNamed("fxFogWaterCausticsTexture", &id);
    constexpr uint32_t kDefault = 0xFFFFFFFF; // D3DX_DEFAULT
    D3DXCreateVolumeTextureFromFileInMemoryEx(g_device, caustics, Asset_GetSize(caustics), kDefault, kDefault, kDefault, 6,
                                    0, kDefault, 0, kDefault, kDefault, 0, nullptr, nullptr, &fog->causticsTexture);
    Asset_Release(caustics);
    fog->time = world->clock.time;
    world->fog = fog;
    return fog;
}

// 0x8231DBB8
void FxFog_Destroy(FxFog* fog)
{
    if (fog->vertexShader)
        Resource_UnbindVertexShaderAndRelease(&fog->vertexShader);
    for (D3DPixelShader** shader : {&fog->pixelShader, &fog->desaturateShader, &fog->desaturateStencilShader, &fog->waterEffectsShader, &fog->waterTransitionShader})
    {
        if (*shader)
            Resource_UnbindPixelShaderAndRelease(shader);
    }
    if (fog->perturbationAsset)
    {
        Asset_Release(const_cast<TextureAsset*>(fog->perturbationAsset));
        fog->perturbationAsset = nullptr;
        fog->perturbationTexture = nullptr;
    }
    if (fog->causticsTexture)
        Resource_UnbindAndRelease(reinterpret_cast<D3DTexture**>(&fog->causticsTexture));
    Mem_Free(fog);
}

// 0x8239FBB0. Gives the entry a new instance of the model and sets the world's box to the model's bounds. The Xbox
// uses the instance unchecked and takes the corners' w from a register it doesn't set here.
void SkyModels_SetModel(SkyModels* block, int32_t index, const AssetId* id, float value,
                                 int32_t marksStencil)
{
    constexpr int kModelBoundsSlot = 5; // chunk 5: its box's low corner at 0x28, its high one at 0x34
    SkyModel& entry = block->models[index];
    if (entry.model)
        DelayedRelease_Free(entry.model);
    entry.model = ModelInstance_Create(id, 0, nullptr, 0);
    entry.scale = value;
    entry.isSpinning = 0;
    entry.marksStencil = marksStencil;
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(entry.model->asset->parts));
    const auto* const box = static_cast<const float*>(chunks->chunks[kModelBoundsSlot]);
    const Vec4 low{box[10], box[11], box[12], 0.0f};
    const Vec4 high{box[13], box[14], box[15], 0.0f};
    WorldBounds_Set(&block->world->bounds, &low, &high);
}

// 0x8239FC90. Sets the entry's spin rates, or stops it spinning when each is a whole number of turns.
void SkyModels_SetSpinRates(SkyModels* block, int32_t index, const float* rates)
{
    constexpr float kInvTwoPi = 0.15915494f;
    SkyModel& entry = block->models[index];
    bool whole = true;
    for (int i = 0; i < 3; ++i)
    {
        const float turns = rates[i] * kInvTwoPi;
        whole = whole && turns - std::trunc(turns) == 0.0f;
    }
    if (whole)
    {
        entry.isSpinning = 0;
        return;
    }
    entry.isSpinning = 1;
    std::memcpy(entry.spinRates, rates, sizeof(entry.spinRates));
}

// 0x822A2A98. Whether the entity is held: its effects' holdCount is up, the game is loading, its world plays a
// cutscene, or their settleTime is above 0. The Xbox is handed the entity's collision effects and the entity.
bool Entity_AreCollisionEffectsHeld(Entity* entity)
{
    const CollisionEffects& effects = entity->collisionInfo.effects;
    const bool held = effects.holdCount > 0 || Game_IsLoading() ||
                      reinterpret_cast<GameWorld*>(entity->world)->cutscenePlayer->current;
    return (effects.settleTime > 0.0f) | held;
}

// 0x82536B18. Direction index of 13: axis tilted by coneAngle about the unit y point moved by placement (not for 12),
// turned index/13 of a circle about axis.
Vec4 LevelPusher_GetCastDirection(LevelPusher* object, uint32_t index)
{
    constexpr uint32_t kDirections = 13;
    constexpr float kTwoPi = 6.2831855f;
    Vec4 tilt{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
    if (index != kDirections - 1)
    {
        const Vec4& up = object->placement.r[1];
        const Vec4& origin = object->placement.r[3];
        const Vec4 axis =
            Vec3_Normalize(Vec4{up.x + origin.x, up.y + origin.y, up.z + origin.z, up.w + origin.w});
        const float half = object->coneAngle * 0.5f;
        const float s = std::sin(half);
        tilt = Vec4{axis.x * s, axis.y * s, axis.z * s, std::cos(half)};
    }
    const Vec4 tilted = Quat_Rotate(tilt, object->axis);
    const Vec4 axis = Vec3_Normalize(object->axis);
    const float half = static_cast<float>(static_cast<int32_t>(index)) * kTwoPi * (1.0f / kDirections) * 0.5f;
    const float s = std::sin(half);
    const Vec4 turn{axis.x * s, axis.y * s, axis.z * s, std::cos(half)};
    return Quat_Rotate(turn, tilted);
}

// 0x82537280
void LevelPusher_UpdatePlacement(LevelPusher* object)
{
    constexpr Vec4 kQuarterTurnX = {0.70710677f, 0.0f, 0.0f, 0.70710677f}; // unk_82105F30
    Matrix44 placement = Matrix44_RotationQuaternion(Quat_Multiply(object->rotation, kQuarterTurnX));
    placement.r[3].x += object->position.x;
    placement.r[3].y += object->position.y;
    placement.r[3].z += object->position.z;
    object->inversePlacement = Matrix_Inverse(placement);
    object->placement = placement;
}

// 0x82536018
LevelPusher* LevelPusher_Create(WorldLevel* level, int32_t unk, float strength,
                                                     float length, float nearRadius, float farRadius, Entity* entity,
                                                     void* body, const Vec4& position, const Vec4& rotation,
                                                     int32_t isActive, int32_t isKept, int32_t unk9)
{
    constexpr uint32_t kDirections = 13;
    auto* const object =
        static_cast<LevelPusher*>(Mem_AllocZeroed(sizeof(LevelPusher)));
    object->length = length;
    object->nearRadius = nearRadius;
    object->farRadius = farRadius;
    object->unk50 = unk;
    object->strength = strength;
    object->spreadsBodies = 0;
    object->unk3C = unk9;
    object->position = position;
    object->rotation = rotation;
    object->coneAngle = Math_AtanFast(farRadius / length);
    object->castLength = object->farRadius / Math_PolynomialSin(object->coneAngle);
    object->averageReach = 1.0f;
    std::memset(object->castsBlocked, 0, sizeof(object->castsBlocked));
    std::memset(object->castHits, 0, sizeof(object->castHits));
    for (uint32_t i = 0; i < kDirections; ++i)
        object->castReaches[i] = object->castLength;
    object->strength = strength;
    object->nextStrength = strength;
    object->entity = entity;
    object->body = body;
    object->phantom = nullptr;
    object->isActive = isActive;
    object->nextPosition = position;
    object->nextIsActive = isActive;
    object->nextRotation = rotation;
    LevelPusher_UpdatePlacement(object);
    object->axis = Quat_Rotate(object->rotation, Vec4{kVecUnitZ.x, kVecUnitZ.y, kVecUnitZ.z, 0.0f});
    InlineArray* const list = isKept ? &level->keptPushers : &level->pushers;
    *static_cast<LevelPusher**>(InlineArray_Push(list)) = object;
    return object;
}

// The phantom of a level's 0x1B4C entry (vtable 0x82003920, 0xF0 bytes on the Xbox): an hkpAabbPhantom keeping the
// bodies overlapping it, each with a mass changer against referenceBody while one is wanted.
class LevelPusherPhantom final : public HavokAabbPhantom
{
public:
    struct Entry // 12 bytes on the Xbox
    {
        void* body;                         // 0x00, a body overlapping it
        HavokReferencedObject* massChanger; // 0x04, its hkpMassChangerUtil against referenceBody, or null
        int32_t hasLeft;                    // 0x08, set once it stopped overlapping
    };

    explicit LevelPusherPhantom(const Vec4* aabb);
    ~LevelPusherPhantom() override;
    static void operator delete(void* p, std::size_t size);
    void AddOverlappingCollidable(const HavokCdBody* collidable) override;
    void RemoveOverlappingCollidable(const HavokCdBody* collidable) override;

    Entry* Find(const void* body);

    Entry* entries = nullptr;             // 0xD0, an hkArray
    int32_t entryCount = 0;               // 0xD4, how many
    int32_t capacityAndFlags = INT32_MIN; // 0xD8, the capacity and flags; the sign bit means no storage of its own
    void* referenceBody = nullptr;        // 0xDC, the body the mass changers are against
    RecursiveLock lock{};                 // 0xE0
};

namespace
{
constexpr int32_t kPhantomMemoryClass = 49;
constexpr int32_t kChangerMemoryClass = 13;
constexpr int32_t kChangerSize = 32;           // an hkpMassChangerUtil on the Xbox
constexpr uint32_t kPhantomFilterInfo = 19;
constexpr uint32_t kPropertyNoMassChange = 8201; // the shape table property; such bodies get no mass changer
constexpr uint32_t kLayerNoMassChange = 20;

// Lets the mass changer go from its body, then drops it.
void ReleaseChanger(HavokReferencedObject*& changer)
{
    if (void* const body = HavokMassChanger_BodyA(changer))
    {
        HavokMassChanger_LetGo(changer, body);
        HavokEntity_CompactCollisionListeners(body);
    }
    HavokReferencedObject_RemoveReference(changer);
    changer = nullptr;
}
} // namespace

// Inlined in 0x82536370. Room for 50 entries from the start.
LevelPusherPhantom::LevelPusherPhantom(const Vec4* aabb) : HavokAabbPhantom(aabb, kPhantomFilterInfo)
{
    constexpr int32_t kReserved = 50;
    hkArrayUtil__reserve(&entries, kReserved, sizeof(Entry));
}

// 0x82350D38
LevelPusherPhantom::~LevelPusherPhantom()
{
    for (int32_t i = 0; i < entryCount; ++i)
    {
        if (entries[i].massChanger)
            ReleaseChanger(entries[i].massChanger);
    }
    if (capacityAndFlags >= 0)
        hkThreadMemory_deallocateChunk(t_havokThreadMemory, entries,
                                       static_cast<int32_t>(sizeof(Entry)) * (capacityAndFlags & 0x3FFFFFFF), 23);
}

// 0x82350CD8 is the deleting form, which frees the chunk by its memSizeAndFlags.
void LevelPusherPhantom::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kPhantomMemoryClass);
}

LevelPusherPhantom::Entry* LevelPusherPhantom::Find(const void* body)
{
    for (int32_t i = 0; i < entryCount; ++i)
    {
        if (entries[i].body == body)
            return &entries[i];
    }
    return nullptr;
}

// 0x82350E48. A body other than referenceBody starts overlapping: it's added, or kept if it was leaving.
void LevelPusherPhantom::AddOverlappingCollidable(const HavokCdBody* collidable)
{
    RecursiveLock_Enter(&lock, 1, platform::CurrentThreadId() + 1);
    void* const body = HavokCollidable_Entity(collidable);
    if (body && body != referenceBody)
    {
        if (Entry* const entry = Find(body))
        {
            entry->hasLeft = 0;
        }
        else
        {
            if (entryCount == (capacityAndFlags & 0x3FFFFFFF))
                hkArrayUtil__reserveMore(&entries, sizeof(Entry));
            entries[entryCount++] = Entry{body, nullptr, 0};
        }
    }
    HavokAabbPhantom::AddOverlappingCollidable(collidable);
    RecursiveLock_Leave(&lock);
}

// 0x82350F60. A body other than referenceBody stops overlapping: it's marked to go at the next purge.
void LevelPusherPhantom::RemoveOverlappingCollidable(const HavokCdBody* collidable)
{
    RecursiveLock_Enter(&lock, 1, platform::CurrentThreadId() + 1);
    void* const body = HavokCollidable_Entity(collidable);
    if (body && body != referenceBody)
    {
        if (Entry* const entry = Find(body))
            entry->hasLeft = 1;
    }
    HavokAabbPhantom::RemoveOverlappingCollidable(collidable);
    RecursiveLock_Leave(&lock);
}

// 0x82351458
void LevelPusherPhantom_RemoveEntity(LevelPusherPhantom* phantom, void* body)
{
    if (!body)
        return;
    for (int32_t i = 0; i < phantom->entryCount; ++i)
    {
        LevelPusherPhantom::Entry& entry = phantom->entries[i];
        if (entry.body != body)
            continue;
        if (entry.massChanger)
            ReleaseChanger(entry.massChanger);
        entry = phantom->entries[--phantom->entryCount];
        --i;
    }
}

namespace
{
// 0x82351028. Drops the bodies that stopped overlapping, last into their place.
void LevelPusherPhantom_PurgeRemovedEntries(LevelPusherPhantom* phantom)
{
    for (int32_t i = 0; i < phantom->entryCount; ++i)
    {
        LevelPusherPhantom::Entry& entry = phantom->entries[i];
        if (!entry.hasLeft)
            continue;
        if (entry.massChanger)
            ReleaseChanger(entry.massChanger);
        entry = phantom->entries[--phantom->entryCount];
        --i;
    }
}

// 0x82351140. With enable and referenceBody, each overlapping body without one gets a mass changer against it, unless
// it has property 8201 or is on layer 20; otherwise they lose theirs. Changers whose body went are dropped.
void LevelPusherPhantom_UpdateMassChangers(LevelPusherPhantom* phantom, int32_t enable)
{
    constexpr float kMassA = 0.1f;
    constexpr float kMassB = 1.0f;
    for (int32_t i = 0; i < phantom->entryCount; ++i)
    {
        LevelPusherPhantom::Entry& entry = phantom->entries[i];
        if (!entry.hasLeft)
        {
            if (enable && phantom->referenceBody)
            {
                void* const body = entry.body;
                if (body && body != phantom->referenceBody && !HavokEntity_HasProperty(body, kPropertyNoMassChange) &&
                    (HavokEntity_FilterInfo(body) & 0x3F) != kLayerNoMassChange && !entry.massChanger)
                {
                    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kChangerSize,
                                                                      kChangerMemoryClass);
                    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kChangerSize;
                    entry.massChanger = hkpMassChangerUtil_ctor(memory, phantom->referenceBody, body, kMassA, kMassB);
                }
            }
            else if (entry.massChanger)
            {
                ReleaseChanger(entry.massChanger);
            }
        }
        if (entry.massChanger && !HavokMassChanger_BodyA(entry.massChanger))
        {
            HavokReferencedObject_RemoveReference(entry.massChanger);
            entry.massChanger = nullptr;
        }
    }
}

} // namespace

// 0x82351370. A new body for the mass changers drops every one there is.
void LevelPusherPhantom_SetReferenceBody(LevelPusherPhantom* phantom, void* body)
{
    if (body != phantom->referenceBody)
    {
        for (int32_t i = 0; i < phantom->entryCount; ++i)
        {
            if (phantom->entries[i].massChanger)
                ReleaseChanger(phantom->entries[i].massChanger);
        }
    }
    phantom->referenceBody = body;
}

namespace
{
// 0x82536370. Makes the entry's phantom over its box, owned by its entity, and adds it to the world.
void LevelPusher_CreatePhantom(WorldLevel* level, LevelPusher* object)
{
    void* const physics = level->pusherWorld->physics.havokWorld;
    Vec4 aabb[2];
    LevelPusher_GetAabb(object, &aabb[0], &aabb[1]);
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(LevelPusherPhantom), kPhantomMemoryClass);
    auto* const phantom = new (memory) LevelPusherPhantom(aabb);
    phantom->memSizeAndFlags = sizeof(LevelPusherPhantom);
    object->phantom = phantom;
    HavokWorldObject_SetUserData(phantom, object->entity);
    hkpWorld_AddPhantom(physics, object->phantom);
}

// 0x82536470. While pushing, wakes every body still overlapping and moves the phantom to the entry's box.
void LevelPusher_MovePhantom(LevelPusher* object)
{
    if (!object->isActive)
        return;
    LevelPusherPhantom* const phantom = object->phantom;
    for (LevelPusherPhantom::Entry* it = phantom->entries; it < phantom->entries + phantom->entryCount; ++it)
    {
        if (!it->hasLeft && it->body)
            hkpEntity_Activate(it->body);
    }
    Vec4 aabb[2];
    LevelPusher_GetAabb(object, &aabb[0], &aabb[1]);
    hkpAabbPhantom_SetAabb(phantom, aabb);
}

// 0x825366D8. A point of the body inside the entry's cone is pushed straight away from position (toward it for a
// negative strength) by strength times the falloff: a contact on the body's entity, and an impulse ten times that.
// Within 25 of position, a part breaking off there takes the impulse in place of a breakable entity's body.
void LevelPusher_PushBodyAtPoint(LevelPusher* object, void* body, const Vec4* point, int32_t key)
{
    constexpr float kPartRange = 25.0f;      // flt_820FEE04
    constexpr float kImpulseScale = -10.0f;  // flt_8210A0E8
    constexpr int32_t kNoContactId = -2;
    constexpr uint32_t kContactFlags = 2;
    float falloff = 0.0f;
    if (!LevelPusher_IsPointInCone(point, &object->inversePlacement, object->nearRadius, object->farRadius, object->length, &falloff))
        return;
    const Vec4 offset = {point->x - object->position.x, point->y - object->position.y, point->z - object->position.z,
                         point->w - object->position.w};
    const float lengthSquared = offset.x * offset.x + offset.y * offset.y + offset.z * offset.z;
    const float length = lengthSquared == 0.0f ? 0.0f : std::sqrt(lengthSquared);
    const float inverse = 1.0f / length;
    Vec4 direction = {offset.x * inverse, offset.y * inverse, offset.z * inverse, offset.w * inverse};
    if (object->strength < 0.0f)
        direction = {-direction.x, -direction.y, -direction.z, -direction.w};
    const float strength = -std::fabs(object->strength * falloff);
    const Vec4 impulse = {direction.x * strength, direction.y * strength, direction.z * strength,
                          direction.w * strength};
    auto* const owner = static_cast<Entity*>(HavokEntity_UserData(body));
    void* part = nullptr;
    Entity_RecordContactAtShapeKey(owner, body, object->entity, nullptr, point, &direction, &impulse, key, kNoContactId,
                         kContactFlags, length < kPartRange ? &part : nullptr);
    const Vec4 scaled = {impulse.x * kImpulseScale, impulse.y * kImpulseScale, impulse.z * kImpulseScale,
                         impulse.w * kImpulseScale};
    if (owner->probeAction || (owner->bodyFlags & 0x40))
    {
        if (part)
            hkpRigidBody_applyLinearImpulse(part, &scaled);
    }
    else if (hkpRigidBody_getMass(HavokEntity_Motion(body)) > 0.0f)
    {
        // The Xbox gives all of it every frame, however long that is.
        const float frames = owner->frameTime * kXboxFrameRate;
        const Vec4 push = {scaled.x * frames, scaled.y * frames, scaled.z * frames, scaled.w * frames};
        hkpRigidBody_applyLinearImpulse(body, &push);
    }
}

// 0x82536518. While pushing, each body overlapping the phantom whose entity isn't the pushed one is pushed at each
// shape subpart of its extended mesh (also under a type 11 shape), or else at its position.
void LevelPusher_PushOverlappingBodies(LevelPusher* object)
{
    constexpr int32_t kShapeBvTree = 11;
    constexpr int32_t kShapeExtendedMesh = 15;
    if (!object->isActive || !object->entity || !object->phantom)
        return;
    for (int32_t i = 0; i < HavokPhantom_OverlapCount(object->phantom); ++i)
    {
        const HavokCdBody* root = HavokPhantom_OverlapCollidable(object->phantom, i);
        while (const HavokCdBody* const parent = HavokCdBody_Parent(root))
            root = parent;
        void* const body = HavokCollidable_Entity(root);
        if (!body)
            continue;
        void* const owner = HavokEntity_UserData(body);
        if (!owner || owner == object->entity)
            continue;
        const void* const shape = HavokEntity_Shape(body);
        const int32_t type = HavokShape_Type(shape);
        const void* mesh = nullptr;
        if (type == kShapeBvTree)
            mesh = HavokShape_MoppCollection(shape);
        else if (type == kShapeExtendedMesh)
            mesh = shape;
        if (!mesh)
        {
            const Vec4 position = HavokEntity_Position(body);
            LevelPusher_PushBodyAtPoint(object, body, &position, -1);
            continue;
        }
        for (int32_t j = 0; j < HavokExtendedMesh_ShapeSubpartCount(mesh); ++j)
        {
            Vec4 local;
            if (!HavokExtendedMesh_ShapeSubpartPoint(mesh, j, &local))
                continue;
            Matrix44 transform;
            HavokRigidBody_GetCurrentTransform(&transform, body);
            Vec4 point;
            hkVector4_setTransformedPos(&point, &transform, &local);
            LevelPusher_PushBodyAtPoint(object, body, &point,
                                       static_cast<int32_t>(HavokExtendedMesh_ShapeSubpartKey(mesh, j)));
        }
    }
}

// 0x825368C8. While pushing, casts a half-unit sphere along the current direction from 0.7 to 0.7 + castLength past
// position (skipping body unless castsHitBody), noting what it hit and how far; after the 13th, averageReach is
// their mean share of castLength. While not pushing, every direction is reset.
void LevelPusher_StepCast(LevelPusher* object, GameWorld* world)
{
    constexpr uint32_t kDirections = 13;
    constexpr float kOffset = 0.7f;          // flt_8210050C
    constexpr float kCastRadius = 0.5f;      // flt_82000B88
    constexpr float kInverseDirections = 0.07692308f; // flt_82109AC8
    constexpr uint32_t kCastMask = 4;
    if (!object->isActive)
    {
        std::memset(object->castsBlocked, 0, sizeof(object->castsBlocked));
        std::memset(object->castHits, 0, sizeof(object->castHits));
        for (float& reach : object->castReaches)
            reach = object->castLength;
        return;
    }
    const uint32_t index = object->castIndex;
    const Vec4 direction = LevelPusher_GetCastDirection(object, index);
    const Vec4& base = object->position;
    const float top = object->castLength + kOffset;
    const Vec4 from = {direction.x * kOffset + base.x, direction.y * kOffset + base.y, direction.z * kOffset + base.z,
                       direction.w * kOffset + base.w};
    Vec4 to = {direction.x * top + base.x, direction.y * top + base.y, direction.z * top + base.z,
               direction.w * top + base.w};
    WorldQuery* const query = WorldQueries_ClaimQuery(world->queries);
    if (!object->castsHitBody)
        *static_cast<void**>(InlineArray_Push(&query->ignored)) = object->body;
    float reach;
    if (WorldQuery_SphereCast(query, &from, &to, kCastRadius, kCastMask, 0, 0, 0))
    {
        const auto* const record = reinterpret_cast<const CastHit*>(query->results[0].hits->begin);
        object->castHits[index] = record->body;
        object->castsBlocked[index] = 1;
        const float dx = base.x - to.x;
        const float dy = base.y - to.y;
        const float dz = base.z - to.z;
        reach = std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    else
    {
        object->castHits[index] = nullptr;
        object->castsBlocked[index] = 0;
        reach = object->castLength;
    }
    object->castReaches[index] = reach;
    query->ignored.end = query->ignored.data;
    query->ignored.count = 0;
    query->world->objectGrid.slotsInUse[query->slot] = 0;

    object->castIndex = (index + 1) % kDirections;
    if (object->castIndex)
        return;
    const float scale = 1.0f / object->castLength;
    object->averageReach = 0.0f;
    for (const float share : object->castReaches)
        object->averageReach = share * scale + object->averageReach;
    object->averageReach *= kInverseDirections;
}
} // namespace

// 0x82536230
int32_t LevelPushers_HasBodyInside(WorldLevel* level, void* body)
{
    for (const InlineArray* list : {&level->keptPushers, &level->pushers})
    {
        auto** const end = InlineArray_End<LevelPusher*>(*list);
        for (auto** it = InlineArray_Begin<LevelPusher*>(*list); it < end; ++it)
        {
            const LevelPusher* const object = *it;
            if (!object->isActive || !object->phantom)
                continue;
            const LevelPusherPhantom* const phantom = object->phantom;
            for (const LevelPusherPhantom::Entry* entry = phantom->entries; entry < phantom->entries + phantom->entryCount; ++entry)
            {
                if (entry->hasLeft || !entry->body || entry->body != body)
                    continue;
                if (!object->entity || object->entity != HavokEntity_UserData(entry->body))
                    return 1;
            }
        }
    }
    return 0;
}

namespace
{
// 0x82536E20. The point, moved lead toward position, gets the entry's push added to out when it's in the cone and the
// cast for its direction (12 near the axis) didn't stop short of it; 0 when it isn't.
int32_t LevelPusher_AddPushAtPoint(const LevelPusher* object, void* body, const Vec4* point,
                                    Vec4* out, float lead)
{
    constexpr float kMinusOne = -1.0f;           // flt_820FF2E8
    constexpr float kInverseTwoPi = 0.15915494f; // flt_82109928
    constexpr double kAlmostHalf = 0.49999999;   // dbl_82109918
    constexpr double kTwoPi = 6.2831854820251465; // dbl_82109930
    constexpr float kSectors = 1.9098593f;       // flt_82109CDC, 12 over 2 pi
    constexpr float kRadialShare = 0.7f;         // flt_8210050C
    constexpr int32_t kCentre = 12;
    constexpr int32_t kLastSector = 11;
    if (!object->isActive)
        return 0;
    if (object->entity && HavokEntity_UserData(body) == object->entity)
        return 0;

    Vec4 at = *point;
    if (lead > 0.0f)
    {
        const Vec4 toward = {object->position.x - at.x, object->position.y - at.y, object->position.z - at.z,
                             object->position.w - at.w};
        const float lengthSquared = toward.x * toward.x + toward.y * toward.y + toward.z * toward.z;
        if (lengthSquared != 0.0f)
        {
            const float scale = lead / std::sqrt(lengthSquared);
            at = {toward.x * scale + at.x, toward.y * scale + at.y, toward.z * scale + at.z, toward.w * scale + at.w};
        }
    }
    float falloff = 0.0f;
    const int32_t inside = LevelPusher_IsPointInCone(&at, &object->inversePlacement, object->nearRadius, object->farRadius, object->length,
                                                    &falloff)
                               ? 1
                               : 0;
    if (!inside)
        return 0;

    const Matrix44& m = object->inversePlacement;
    const float localX = m.r[0].x * at.x + (m.r[1].x * at.y + (m.r[2].x * at.z + m.r[3].x));
    const float localZ = m.r[0].z * at.x + (m.r[1].z * at.y + (m.r[2].z * at.z + m.r[3].z));
    const float radius = localX == 0.0f && localZ == 0.0f ? 0.0f : std::sqrt(localZ * localZ + localX * localX);
    const float inner = object->nearRadius - object->farRadius >= 0.0f ? object->farRadius : object->nearRadius;
    int32_t sector = kCentre;
    if (radius >= inner)
    {
        const float turns = Math_AtanFast(kMinusOne / localZ * localX) * kInverseTwoPi;
        const float whole = static_cast<float>(std::nearbyint(static_cast<double>(turns) - kAlmostHalf));
        const float angle = static_cast<float>((static_cast<double>(turns) - whole) * kTwoPi);
        sector = std::max(static_cast<int32_t>(angle * kSectors), 0);
        if (sector >= kLastSector)
            sector = kLastSector;
    }
    if (object->castsBlocked[sector] && object->castHits[sector] != body)
    {
        const Vec4 gap = {object->position.x - at.x, object->position.y - at.y, object->position.z - at.z, 0.0f};
        if (std::sqrt(gap.x * gap.x + gap.y * gap.y + gap.z * gap.z) > object->castReaches[sector])
            return 0;
    }

    const Vec4& axis = object->axis;
    if (!object->spreadsBodies)
    {
        const float strength = object->strength * falloff;
        *out = {axis.x * strength + out->x, axis.y * strength + out->y, axis.z * strength + out->z,
                axis.w * strength + out->w};
        return inside;
    }
    const Vec4 offset = {at.x - object->position.x, at.y - object->position.y, at.z - object->position.z,
                         at.w - object->position.w};
    const float offsetSquared = offset.x * offset.x + offset.y * offset.y + offset.z * offset.z;
    if (!(offsetSquared > 0.0f))
        return inside;
    if (object->straightPushShare > 0.0f && falloff > 1.0f - object->straightPushShare)
    {
        // Close to the source: straight away from position.
        const float scale = kMinusOne / std::sqrt(offsetSquared) * object->strength;
        *out = {offset.x * scale + out->x, offset.y * scale + out->y, offset.z * scale + out->z,
                offset.w * scale + out->w};
        return inside;
    }
    const float along = axis.x * offset.x + axis.y * offset.y + axis.z * offset.z;
    const Vec4 radial = {at.x - (axis.x * along + object->position.x), at.y - (axis.y * along + object->position.y),
                         at.z - (axis.z * along + object->position.z), at.w - (axis.w * along + object->position.w)};
    const float radialLength = std::sqrt(radial.x * radial.x + radial.y * radial.y + radial.z * radial.z);
    if (radialLength > 0.0f)
    {
        const float inverse = 1.0f / radialLength;
        const float width = Math_Remap(falloff, 0.0f, 1.0f, object->nearRadius, object->farRadius);
        const float strength = (1.0f - radialLength / width) * object->strength * falloff * kRadialShare;
        *out = {radial.x * inverse * strength + out->x, radial.y * inverse * strength + out->y,
                radial.z * inverse * strength + out->z, radial.w * inverse * strength + out->w};
    }
    const float strength = object->strength * falloff;
    *out = {axis.x * strength + out->x, axis.y * strength + out->y, axis.z * strength + out->z,
            axis.w * strength + out->w};
    return inside;
}
} // namespace

// 0x82232750. The pushers' push at the point, summed into out from zero; 0 while the world's group 2 holds it off.
int32_t LevelPushers_GetPushAtPoint(WorldLevel* level, void* body, const Vec4* point, Vec4* out,
                                      float lead)
{
    *out = Vec4{0.0f, 0.0f, 0.0f, 0.0f}; // v77
    const GameWorld* const world = level->pusherWorld;
    if (world->holds.holdCounts[2] || world->holds.releaseTimers[2] > 0.0f)
        return 0;
    int32_t pushed = 0;
    for (const InlineArray* list : {&level->keptPushers, &level->pushers})
    {
        auto** const end = InlineArray_End<LevelPusher*>(*list);
        for (auto** it = InlineArray_Begin<LevelPusher*>(*list); it < end; ++it)
            pushed |= LevelPusher_AddPushAtPoint(*it, body, point, out, lead);
    }
    return pushed;
}

// 0x825375F8. The Xbox's Math_Remap leaves its range registers, which the second call reuses.
bool LevelPusher_IsPointInCone(const Vec4* point, const Matrix44* matrix, float bottom, float top, float height,
                              float* falloff)
{
    const Vec4 local = {
        point->x * matrix->r[0].x + point->y * matrix->r[1].x + point->z * matrix->r[2].x + matrix->r[3].x,
        point->x * matrix->r[0].y + point->y * matrix->r[1].y + point->z * matrix->r[2].y + matrix->r[3].y,
        point->x * matrix->r[0].z + point->y * matrix->r[1].z + point->z * matrix->r[2].z + matrix->r[3].z, 0.0f};
    if (local.y < 0.0f || local.y > height)
        return false;
    *falloff = 1.0f - Math_Remap(local.y, 0.0f, height, 0.0f, 1.0f);
    const float radius = Math_Remap(local.y, 0.0f, height, bottom, top);
    return local.x * local.x + local.z * local.z <= radius * radius;
}

// 0x825378C8. The box about the square inside its circle at both ends of the entry's cone, placed by rotation at
// position.
void LevelPusher_GetAabb(const LevelPusher* object, Vec4* min, Vec4* max)
{
    const float radius = object->nearRadius - object->farRadius >= 0.0f ? object->nearRadius : object->farRadius;
    const float half = std::sqrt(radius * radius * 0.5f);
    Matrix44 placement = Matrix44_RotationQuaternion(object->rotation);
    placement.r[3] = Vec4{object->position.x, object->position.y, object->position.z, 1.0f};
    const float xs[2] = {-half, half};
    const float zs[2] = {0.0f, object->length};
    bool first = true;
    for (const float z : zs)
    {
        for (const float y : xs)
        {
            for (const float x : xs)
            {
                const Vec4 corner = {
                    x * placement.r[0].x + y * placement.r[1].x + z * placement.r[2].x + placement.r[3].x,
                    x * placement.r[0].y + y * placement.r[1].y + z * placement.r[2].y + placement.r[3].y,
                    x * placement.r[0].z + y * placement.r[1].z + z * placement.r[2].z + placement.r[3].z,
                    x * placement.r[0].w + y * placement.r[1].w + z * placement.r[2].w + placement.r[3].w};
                if (first)
                {
                    *min = corner;
                    *max = corner;
                    first = false;
                    continue;
                }
                *min = {std::min(min->x, corner.x), std::min(min->y, corner.y), std::min(min->z, corner.z),
                        std::min(min->w, corner.w)};
                *max = {std::max(max->x, corner.x), std::max(max->y, corner.y), std::max(max->z, corner.z),
                        std::max(max->w, corner.w)};
            }
        }
    }
}

// 0x821BE770. The keptPushers entries keep their phantoms. Each pushers entry with isReleased 1 is freed; each other
// one takes its new settings, steps its cast, and pushes what overlaps it.
void LevelPushers_Update(WorldLevel* level)
{
    for (auto** it = InlineArray_Begin<LevelPusher*>(level->keptPushers);
         it < InlineArray_End<LevelPusher*>(level->keptPushers); ++it)
    {
        LevelPusher* const object = *it;
        // The Xbox purges before checking for a phantom, so the first step reads through a null one.
        if (object->phantom)
            LevelPusherPhantom_PurgeRemovedEntries(object->phantom);
        if (object->phantom)
            LevelPusher_MovePhantom(object);
        else
            LevelPusher_CreatePhantom(level, object);
    }

    InlineArray& list = level->pushers;
    auto** end = InlineArray_End<LevelPusher*>(list);
    for (auto** it = InlineArray_Begin<LevelPusher*>(list); it < end; ++it)
    {
        LevelPusher* const object = *it;
        if (object->isReleased == 1)
        {
            if (object->phantom)
            {
                hkpWorld_RemovePhantom(level->pusherWorld->physics.havokWorld, object->phantom);
                hkReferencedObject_removeReference(object->phantom);
                object->phantom = nullptr;
            }
            Mem_Free(object);
            InlineArray_RemoveUnordered(&list, it);
            --it;
            --end;
            continue;
        }
        if (!object->phantom)
            LevelPusher_CreatePhantom(level, object);
        LevelPusherPhantom_PurgeRemovedEntries(object->phantom);
        if (object->nextSpreads)
        {
            LevelPusherPhantom_SetReferenceBody(object->phantom, object->body);
            LevelPusherPhantom_UpdateMassChangers(object->phantom, object->nextIsActive);
        }
        else if (object->spreadsBodies)
        {
            LevelPusherPhantom_UpdateMassChangers(object->phantom, 0);
        }
        if (object->nextIsActive && !object->isActive)
            object->castIndex = 12;
        object->isActive = object->nextIsActive;
        object->strength = object->nextStrength;
        object->spreadsBodies = object->nextSpreads;
        object->position = object->nextPosition;
        object->rotation = object->nextRotation;
        if (object->placementChanged)
        {
            object->axis = Quat_Rotate(object->rotation, Vec4{kVecUnitZ.x, kVecUnitZ.y, kVecUnitZ.z, 0.0f});
            LevelPusher_UpdatePlacement(object);
            object->placementChanged = 0;
        }
        LevelPusher_StepCast(object, level->pusherWorld);
        LevelPusher_MovePhantom(object);
        LevelPusher_PushOverlappingBodies(object);
    }
}

// 0x825376C8. Tests the span from 0.7 to 0.7 + castLength along the pusher's current direction against the water.
// With its end under the surface, the entity makes a splash, scaled by nextStrength and the place they meet.
void LevelPusher_SplashWater(LevelPusher* object)
{
    constexpr float kOffset = 0.7f;     // flt_8210050C
    constexpr float kMinSpan = 0.01f;   // flt_821051C0
    Entity* const entity = object->entity;
    if (!entity || !object->isActive || object->isReleased > 0)
        return;
    const uint32_t index = object->castIndex;
    if (object->castsBlocked[index])
        return;
    const Vec4 direction = LevelPusher_GetCastDirection(object, index);
    const Vec4& base = object->nextPosition;
    float height = object->castLength + kOffset;
    const Vec4 low = {direction.x * kOffset + base.x, direction.y * kOffset + base.y, direction.z * kOffset + base.z,
                      direction.w * kOffset + base.w};
    const Vec4 top = {direction.x * height + base.x, direction.y * height + base.y, direction.z * height + base.z,
                      direction.w * height + base.w};
    auto* const world = reinterpret_cast<GameWorld*>(entity->world);
    if (!world->water || !LevelWater_GetHeight(world->water, &top.x, &height, nullptr, 0))
        return;
    if (top.y > height || std::fabs(top.y - low.y) <= kMinSpan)
        return;

    float t = (top.y - height) / (top.y - low.y);
    t = t >= 0.0f ? t : 0.0f;
    t = t - 1.0f >= 0.0f ? 1.0f : t;
    const float strength = (1.0f - t) * object->nextStrength;
    if (!entity->collisionInfo.effects.mayPlay || Entity_AreCollisionEffectsHeld(entity))
        return;
    const Vec4 span = {top.x - low.x, top.y - low.y, top.z - low.z, top.w - low.w};
    const Vec4 point = {t * span.x + low.x, t * span.y + low.y, t * span.z + low.z, t * span.w + low.w};
    const float lengthSquared = span.x * span.x + span.y * span.y + span.z * span.z;
    // The Xbox normalises with a reciprocal square root estimate and a refinement; a zero span stays zero.
    Vec4 force = {};
    if (lengthSquared != 0.0f)
    {
        const float scale = strength / std::sqrt(lengthSquared);
        force = {span.x * scale, span.y * scale, span.z * scale, span.w * scale};
    }
    Entity_SplashAtPoint(entity, 1.0f, point, force);
}

// 0x821B57F8. Whether the point is inside one of the world's 0x1080 boxes and over a texel of its DXT5 texture
// with nonzero alpha; only the first box holding it is asked. The Xbox takes the world's 0x107C.
bool World_IsOnScatterPatch(GameWorld* world, const Vec4& point)
{
    for (const ScatterPatch* entry = InlineArray_Begin<ScatterPatch>(world->scatterPatches);
         entry < InlineArray_End<ScatterPatch>(world->scatterPatches); ++entry)
    {
        if (!(point.x > entry->lowCorner.x && point.x < entry->highCorner.x && point.z > entry->lowCorner.z &&
              point.z < entry->highCorner.z && point.y > entry->lowCorner.y && point.y < entry->highCorner.y))
            continue;
        const float u = entry->uvScale[0] * point.x + entry->uvOffset[0];
        const float v = entry->uvScale[1] * point.z + entry->uvOffset[1];
        if (!entry->coverageTexture || !entry->coverageBlocks)
            return false;
        const int32_t width = entry->coverageTexture->width;
        const int32_t height = entry->coverageTexture->height;
        if (entry->coverageTexture->format != kDxgiBc3Unorm || !width || !height)
            return false;
        // fctiwz truncates and negatives become 0. The Xbox caps the result at the size, a texel past the end that its
        // padding holds; the port has none, so it's one less here.
        const int32_t x = std::clamp(static_cast<int32_t>(static_cast<float>(width) * u), 0, width - 1);
        const int32_t y = std::clamp(static_cast<int32_t>(static_cast<float>(height) * v), 0, height - 1);
        return Texture_SampleDxt5Alpha(entry->coverageBlocks, width, x, y) != 0;
    }
    return false;
}

// 0x821BE148. Eases each pad's entity speed towards its ground speed capped at 6, faster in vehicle states 150-153
// and 156-161, and flags its vehicle while it's over a marked texel of the world's 0x1080 boxes.
void WorldPlayers_UpdateGroundSpeeds(WorldPlayer* pads, GameWorld* world)
{
    constexpr float kMaxSpeed = 6.0f;  // flt_82108A18
    constexpr float kFast = 2.0f;      // flt_820FF0B0
    constexpr float kSlowDown = 0.04f; // flt_821004F4
    constexpr float kSpeedUp = 5.0f;   // flt_82104B08
    for (int i = 0; i < 4; ++i)
    {
        WorldPlayer& pad = pads[i];
        Entity* const entity = pad.entity;
        if (!entity)
            continue;
        ActorBody* const vehicle = entity->body;
        bool special = false;
        if (vehicle)
        {
            const int32_t state = vehicle->state;
            special = (state >= 150 && state <= 153) || (state >= 156 && state <= 161);
        }
        float dt = WorldFrameTime(world);
        float target;
        if (special)
        {
            target = kMaxSpeed;
            dt *= kFast;
        }
        else
        {
            const float speed = std::sqrt(entity->velocity.x * entity->velocity.x + entity->velocity.z * entity->velocity.z);
            target = speed - kMaxSpeed >= 0.0f ? kMaxSpeed : speed;
        }
        float current = pad.groundSpeed;
        const float diff = target - current;
        if (target < current)
        {
            current = diff * kSlowDown + current;
        }
        else
        {
            const float step = dt * kSpeedUp;
            float change = diff + step >= 0.0f ? diff : -step;
            change = change - step >= 0.0f ? step : change;
            current = change + current;
        }
        pad.groundSpeed = current;
        if (vehicle)
        {
            if (World_IsOnScatterPatch(world, entity->position))
                vehicle->flags->flags56 |= 0x02;
            else
                vehicle->flags->flags56 &= ~0x02;
        }
    }
}

// 0x823952C0. Walks the entity tree, stepping each entity that isn't held with its own share of the world's time.
void EntityNode_StepTree(EntityNode* node, GameWorld* world)
{
    while (node)
    {
        EntityNode* const next = node->nextSibling;
        Entity* const entity = Entity_FromNode(node);
        if (!entity->removalLink.prev)
        {
            entity->frameTime = entity->timeScale * WorldFrameTime(world);
            reinterpret_cast<WorldActorObject*>(entity)->Step(world);
        }
        if (node->firstChild)
            EntityNode_StepTree(node->firstChild, world);
        node = next;
    }
}

// 0x8221EFE8. Settles the 0x89C list's bodies, then updates the avatar and the entity tree.
void World_LateStepEntities(GameWorld** block)
{
    GameWorld* const world = *block;
    for (WorldActorEntry* entry = world->actors; entry < world->actorsEnd; ++entry)
    {
        const ActorCapsule* const x = reinterpret_cast<Entity*>(entry->actor)->body->capsule;
        if (!x)
            continue;
        bool settle = x->entity->isHeld == 0;
        if (x->body->flags->flags48 & 0x40)
            settle = settle && x->entity->noCarryCount != 0;
        if (settle)
        {
            const Vec4 zero{0.0f, 0.0f, 0.0f, 0.0f};
            hkpCharacterRigidBody_setLinearVelocity(x->characterBody, &zero, x->entity->frameTime);
        }
    }
    if (world->background)
        static_cast<WorldActorObject*>(world->background)->StepAfterPhysics(world);
    EntityNode_LateStepTree(world->entityRoot, world);
}

// 0x825138C0, handed level + 0x4820 on the Xbox. Makes the hint the level's, keeping the one before in previousHint;
// that one comes back when its timer was running, the new one's time isn't shorter and its flag isn't set unless
// the new one's is. False when it's the same dialog.
bool WorldLevel_SetHint(WorldLevel* level, Profile* player, const LevelDialogHint* hint)
{
    constexpr float kNoTime = -1.0f; // flt_820FF2E8
    auto flagSet = [player](const char* name) {
        const int32_t index = WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                                             g_gameStateDefinition.flagNames + 1, name);
        const uint32_t flag = index == -1 ? 0 : static_cast<uint32_t>(index + 1);
        return flag && (player->flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
    };
    if (Movie_SameAsset(&level->hint.dialogId, &hint->dialogId))
        return false;
    level->previousHint = level->hint;
    level->hint.dialogId = hint->dialogId;
    std::memcpy(level->hint.flagName, hint->flagName, sizeof(hint->flagName));
    level->hint.delay = hint->delay;
    bool oldSet = true;
    float oldTime = kNoTime;
    if (level->previousHint.dialogId)
    {
        oldSet = flagSet(level->previousHint.flagName);
        oldTime = level->previousHint.delay;
    }
    const bool newSet = flagSet(level->hint.flagName);
    if (oldTime != kNoTime && level->hintTimer == oldTime && hint->delay >= oldTime && (!oldSet || newSet))
        level->hint = level->previousHint;
    level->hintPlayer = player;
    level->hintTimer = flagSet(level->hint.flagName) ? level->hint.delay : 0.0f;
    return true;
}

// 0x82513AC8, handed level + 0x4820 on the Xbox. Queues the dialog for the level's player, then sets the named flag.
bool WorldLevel_QueueHintDialog(WorldLevel* level, GameWorld* world, const uint32_t* dialog)
{
    auto* const dialogs = world->level->dialogQueue;
    if (!*dialog)
        return false;
    const AssetKey key(*dialog);
    if (!FileManager_Contains(&key, 0xFF))
        return false;
    if (!Dialog_QueueAsset(dialogs, dialog, 0, level->hintPlayer, "", 1, nullptr, 0, 0, 0, 0, 0, 0))
        return false;
    const int32_t index =
        WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                       g_gameStateDefinition.flagNames + 1, reinterpret_cast<const char*>(dialog + 1));
    const uint32_t flag = index == -1 ? 0 : static_cast<uint32_t>(index + 1);
    if (flag)
        Player_SetFlag(level->hintPlayer, 0, flag, true);
    return true;
}

// 0x82207320. The world's step: the level's play time and ticks, the level's timers and blocks, the objects, the
// avatar and the entity tree, then the level's fillers, dialogs and time of day.
void WorldLevel_OnWorldStep(void* world)
{
    constexpr uint32_t kMaxPlayTime = 360000000; // 100 hours, in milliseconds
    constexpr float kTicksPerSecond = 300.0f;   // flt_820FF2DC
    GameWorld* const w = static_cast<GameWorld*>(world);
    WorldLevel* const level = w->level;

    if (g_session.hasFirstPlayer)
    {
        if (const uint32_t counter = g_worldInfo[w->levelNumber].playTimeCounter)
        {
            const float frameTime = WorldFrameTime(w);
            int32_t* const counters = g_session.players[0]->counters;
            const uint32_t before = static_cast<uint32_t>(counters[counter]);
            uint32_t after = before - static_cast<uint32_t>(static_cast<int64_t>(frameTime * -1000.0f));
            if (after > kMaxPlayTime)
                after = kMaxPlayTime;
            if (after != before)
                counters[counter] = static_cast<int32_t>(after);
        }
    }

    WorldClock& clock = w->clock;
    const float step = clock.timeScale * g_frameTime;
    if (clock.stopTime != 0.0f)
    {
        const float left = clock.stopTime - step;
        clock.stopTime = left <= 0.0f ? 0.0f : left;
    }
    w->stepTicks = step * kTicksPerSecond;

    const float levelTime = WorldFrameTime(level->eventWorld);
    auto* const timersEnd = InlineArray_End<LevelElementDialogEventEntry>(level->dialogEvents);
    for (auto* entry = InlineArray_Begin<LevelElementDialogEventEntry>(level->dialogEvents); entry < timersEnd; ++entry)
    {
        if (entry->waitTimer != 0.0f)
        {
            entry->waitTimer -= levelTime;
            if (entry->waitTimer < 0.0f)
            {
                entry->nextEventTimer = entry->interval;
                entry->waitTimer = 0.0f;
            }
            continue;
        }
        entry->nextEventTimer -= levelTime;
        if (entry->nextEventTimer < 0.0f)
        {
            WorldMessageDialog message;
            WorldMessage_Init(&message, kObjMsgDirectorBroadcastInterceptableDialog);
            message.dialogId = entry->dialogId;
            ScriptEvents_Add(&level->eventWorld->scriptEvents, &message, &entry->position, entry->eventDuration, entry->eventRadius);
            entry->waitTimer = entry->eventDuration;
        }
    }

    DialogManager_Update(level->dialogQueue);
    CutscenePlayer_UpdateQueue(w->cutscenePlayer);
    Replay_UpdateObjects(&level->script);
    LevelScript_UpdateRecording(&level->script);

    int32_t raised[4];
    bool any = false;
    for (int32_t i = 0; i < 4; ++i)
    {
        raised[i] = 0;
        if (!w->holds.holdCounts[i] && WorldClock_CountDown(&w->holds.world->clock, &w->holds.releaseTimers[i]))
        {
            any = true;
            raised[i] = 1;
        }
    }
    if (any)
    {
        WorldMessage message;
        WorldMessage_Init(&message, kObjMsgActorActionBegin);
        EntityGroupPauses_SendToGroups(&w->holds, &message, raised);
    }

    GameWorld* const owner = w->messageWorld;
    const float ownerTime = WorldFrameTime(owner);
    for (SceneListObject::Link* link = w->sceneObjects.next; link;)
    {
        SceneListObject* const object = SceneListObject::FromLink(link);
        link = link->next;
        object->Step(owner, ownerTime);
    }

    Entity* const avatar = static_cast<Entity*>(w->background);
    if (avatar && !avatar->removalLink.prev)
    {
        avatar->frameTime = avatar->timeScale * WorldFrameTime(w);
        reinterpret_cast<WorldActorObject*>(avatar)->Step(w);
    }
    g_canPumpNetwork = 0;
    EntityNode_StepTree(w->entityRoot, w);
    g_canPumpNetwork = 1;

    Array* const indicators = level->indicators.sets;
    auto** const indicatorsEnd = reinterpret_cast<HudIndicatorSet**>(indicators->end);
    for (auto** it = reinterpret_cast<HudIndicatorSet**>(indicators->begin); it < indicatorsEnd; ++it)
        HudIndicators_UpdateSet(&level->indicators, *it);
    LevelDisplay_Update(level->display, WorldFrameTime(w));
    LevelGame_Step(level);
    MultiplayerSceneStack_Update(&level->menuStack);

    LevelFillers& fillers = level->fillers;
    if (level->fillRequested)
    {
        level->fillRequested = 0;
        LevelFillers_FillRegionsAround(&fillers, &level->fillPosition);
    }
    Vec4 point;
    if (static_cast<uint32_t>(++fillers.stepsSinceQueued) > 2 && LevelFillers_GetViewerPosition(&fillers, &point))
    {
        int32_t budget = 1;
        auto* const end = InlineArray_End<LevelElementFillerRegionEntry>(fillers.regions);
        for (auto* entry = InlineArray_Begin<LevelElementFillerRegionEntry>(fillers.regions); entry < end; ++entry)
        {
            const float margin = entry->fillMargin;
            entry->playerInside = LevelElementFillerRegionEntry_ContainsPoint(entry, Vec4{margin, margin, margin, margin}, point);
            if (entry->playerInside && entry->placedCount < entry->maxCount && budget > 0 &&
                LevelFillers_QueueRandomFiller(&fillers, entry, 0))
                --budget;
        }
    }

    SkyModels_Update(w->skyModels);
    TurningParts_Update(&w->turningParts);
    WorldPlayers_UpdateGroundSpeeds(w->players, w);

    InlineArray& owned = level->townsfolkSpots.madeSpots;
    for (auto** it = InlineArray_Begin<LevelTownsfolkSpot*>(owned);
         it < InlineArray_End<LevelTownsfolkSpot*>(owned);)
    {
        LevelTownsfolkSpot* const entry = *it;
        if (entry->kind != 1 || entry->occupantCount)
        {
            ++it;
            continue;
        }
        Mem_Free(entry);
        *it = nullptr;
        InlineArray_RemoveUnordered(&owned, it);
    }
    auto** const ownedEnd = InlineArray_End<LevelTownsfolkSpot*>(owned);
    for (auto** it = InlineArray_Begin<LevelTownsfolkSpot*>(owned); it < ownedEnd; ++it)
        TownsfolkSpots_UpdateSpot(&level->townsfolkSpots, *it);

    if (level->hint.dialogId)
    {
        if (const RingQueue* const dialogs = level->dialogQueue->queue)
        {
            if (uint8_t* const front = RingQueue_Front(dialogs))
                Dialog_ClearLineMessage(reinterpret_cast<Dialog*>(front), 10000, false);
        }
        level->hintTimer -= WorldFrameTime(w);
        if (level->hintTimer < 0.0f)
        {
            if (WorldLevel_QueueHintDialog(level, w, &level->hint.dialogId))
                level->hint.dialogId = 0;
            else
                level->hintTimer = level->hint.delay;
        }
    }

    auto** const objectsEnd = InlineArray_End<LevelPusher*>(level->pushers);
    for (auto** it = InlineArray_Begin<LevelPusher*>(level->pushers); it < objectsEnd; ++it)
        LevelPusher_SplashWater(*it);
    WorldClock_AdvanceTimeOfDay(&level->timeOfDay);
}

// 0x82532280. The Xbox is handed the block's 0x18.
void VehicleParams_LoadAssets(LevelTubes* params, GameWorld* world)
{
    auto* const lists = static_cast<VehiclePhysicsLists*>(Mem_Alloc(sizeof(VehiclePhysicsLists)));
    params->physicsLists = lists;
    // The Xbox sizes are 272, 64, 76, 68, 8, 4, 160 and 80.
    InlineArray_Init(&lists->wheels, sizeof(VehicleWheelEntry), 10, 1);
    InlineArray_Init(&lists->engines, sizeof(VehicleEngineEntry), 10, 1);
    InlineArray_Init(&lists->thrusters, sizeof(VehicleThrusterEntry), 10, 1);
    InlineArray_Init(&lists->surfaces, sizeof(VehicleSurfaceEntry), 10, 1);
    InlineArray_Init(&lists->boatEntries, sizeof(VehicleBoatEntry), 20, 1);
    InlineArray_Init(&lists->aircushionIds, sizeof(uint32_t), 10, 1);
    InlineArray_Init(&lists->wheelGroups, sizeof(VehicleWheelGroup), 10, 1);
    InlineArray_Init(&lists->springs, sizeof(VehicleSpringEntry), 20, 1);

    AssetId id;
    if (NamedAssets_Find("vehicleFixedParams", &id))
        params->fixedParams = Asset_Get(&id, 0);
    if (!world->quadLists)
        world->quadLists = WorldQuadLists_Create();
    params->quadLists = world->quadLists;
    if (NamedAssets_Find("vehicleFlightFixedParams", &id))
        params->flightFixedParams = Asset_Get(&id, 0);
    if (NamedAssets_Find("vehiclePlaneFixedParams", &id))
        params->planeFixedParams = Asset_Get(&id, 0);
    if (NamedAssets_Find("vehicleHelicopterFixedParams", &id))
        params->helicopterFixedParams = Asset_Get(&id, 0);
    if (NamedAssets_Find("vehicleGlidingFixedParams", &id))
        params->glidingFixedParams = Asset_Get(&id, 0);
    if (NamedAssets_Find("vehicleBoatFixedParams", &id))
        params->boatFixedParams = Asset_Get(&id, 0);
    if (NamedAssets_Find("vehicleBlockGlobals", &id))
        params->blockGlobals = static_cast<const float*>(Asset_Get(&id, 0));
    if (NamedAssets_Find("vehicleBlockDamageLevels", &id))
        params->damageStages = static_cast<const VehicleDamageStage*>(Asset_Get(&id, 0));
    if (NamedAssets_Find("block_properties", &id))
        params->blockProperties = Asset_Get(&id, 0);
    if (NamedAssets_Find("vehicledefaultsettings", &id))
        params->defaultSettings = Asset_Get(&id, 0);
    if (NamedAssets_Find("wheelfxsettings", &id))
        params->wheelFxSettings = Asset_Get(&id, 0);
}

// 0x82532550. The Xbox takes the params from their fixedParams on; the flight to boat assets keep their pointers.
void VehicleParams_ReleaseAssets(LevelTubes* params)
{
    const auto release = [](const void* asset) {
        if (asset)
            Asset_Release(const_cast<void*>(asset));
    };
    const auto releaseAndClear = [](const auto*& asset) {
        if (asset)
        {
            Asset_Release(const_cast<void*>(static_cast<const void*>(asset)));
            asset = nullptr;
        }
    };
    release(params->flightFixedParams);
    release(params->planeFixedParams);
    release(params->helicopterFixedParams);
    release(params->glidingFixedParams);
    release(params->boatFixedParams);
    if (VehiclePhysicsLists* const lists = params->physicsLists)
    {
        InlineArray_Free(&lists->engines);
        InlineArray_Free(&lists->wheels);
        InlineArray_Free(&lists->thrusters);
        InlineArray_Free(&lists->surfaces);
        InlineArray_Free(&lists->boatEntries);
        InlineArray_Free(&lists->aircushionIds);
        InlineArray_Free(&lists->wheelGroups);
        InlineArray_Free(&lists->springs);
        Mem_Free(lists);
        params->physicsLists = nullptr;
    }
    releaseAndClear(params->fixedParams);
    releaseAndClear(params->blockGlobals);
    releaseAndClear(params->damageStages);
    releaseAndClear(params->blockProperties);
    releaseAndClear(params->defaultSettings);
    releaseAndClear(params->wheelFxSettings);
}

namespace
{
constexpr float kNoSurface = 100000.0f;

// A box facing down that holds the entity gives its position's height; otherwise there's no surface.
float GroupBoxHeight(const EnclosedAreaBox* box, const Entity* entity)
{
    if (-box->facing.y > 0.9f)
    {
        auto* const end = InlineArray_End<EnclosedAreaOccupant>(box->occupants);
        for (auto* item = InlineArray_Begin<EnclosedAreaOccupant>(box->occupants); item < end; ++item)
        {
            if (item->entity == entity)
                return box->position.y;
        }
    }
    return kNoSurface;
}

// The level plane through the position.
Vec4 FloorPlane(const Vec4* position)
{
    return Vec4{0.0f, 1.0f, 0.0f, 0.0f - position->y};
}
} // namespace

// 0x825110E8. With a box the Xbox writes the height unchecked.
void EnclosedArea_GetWaterSurface(void* unk, void* body, const Vec4* position, float* height,
                         float* rate, Vec4* plane, Vec4* velocity)
{
    const auto* const entity = static_cast<const Entity*>(HavokEntity_UserData(body));
    if (const EnclosedAreaBox* const box = entity->areaBox)
    {
        if (velocity)
            *velocity = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        *height = GroupBoxHeight(box, entity);
    }
    else
    {
        if (height)
            *height = kNoSurface;
        if (velocity)
            *velocity = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    }
    if (plane)
        *plane = FloorPlane(position);
    if (rate)
        *rate = 60.0f;
}

// 0x82511238
void EnclosedArea_GetThinAir(void* unk, void* body, const Vec4* position, float radius, float* density,
                                  Vec4* push)
{
    if (density)
        *density = 0.001f;
    if (push)
        *push = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
}

// 0x82511270. Only answers when asked for the height.
void EnclosedArea_GetWaterIfHeightAsked(void* unk, void* body, const Vec4* position,
                                  float* height, float* rate, Vec4* plane, Vec4* velocity)
{
    if (!height)
        return;
    if (velocity)
        *velocity = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    const auto* const entity = static_cast<const Entity*>(HavokEntity_UserData(body));
    const EnclosedAreaBox* const box = entity->areaBox;
    *height = box ? GroupBoxHeight(box, entity) : kNoSurface;
    if (rate)
        *rate = 60.0f;
    if (plane)
        *plane = FloorPlane(position);
}

// 0x82513DB8. The level's share of every world message: the multiplayer game, indicators, group boxes, the replay
// script's flames, dialogs and the HUD all drop what a removed avatar leaves.
void WorldLevel_HandleMessage(GameWorld* world, void* message)
{
    const auto* const msg = static_cast<const WorldMessage*>(message);
    void* const object = static_cast<const WorldMessageObject*>(msg)->object;
    WorldLevel* const level = world->level;
    LevelGame_HandleMessage(level, msg);

    if (msg->type == kObjMsgSceneAvatarRemoved)
    {
        HudIndicatorSet* const set = level->indicators.levelSet;
        for (int32_t slot = 0; slot < 2; ++slot)
        {
            if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
                HudIndicators_Remove(set, player, static_cast<Object*>(object), nullptr);
        }
    }
    else if (msg->type == kObjMsgSceneDisplayModeChanged)
    {
        Array* const sets = level->indicators.sets;
        for (auto** it = reinterpret_cast<HudIndicatorSet**>(sets->begin);
             it < reinterpret_cast<HudIndicatorSet**>(sets->end); ++it)
        {
            for (Array* entries : (*it)->entries)
            {
                if (!entries)
                    continue;
                auto* const end = reinterpret_cast<HudIndicatorEntry*>(entries->end);
                for (auto* entry = reinterpret_cast<HudIndicatorEntry*>(entries->begin); entry < end; ++entry)
                    entry->icon = nullptr;
            }
        }
    }

    if (msg->type == kObjMsgSceneAvatarRemoved)
    {
        EnclosedAreas_RemoveEntity(&world->enclosedAreas, static_cast<Entity*>(object));
    }
    else if (msg->type == kObjMsgSceneEnclosedAreasReset)
    {
        auto* const groupsEnd = InlineArray_End<EnclosedArea>(world->enclosedAreas);
        for (auto* group = InlineArray_Begin<EnclosedArea>(world->enclosedAreas); group < groupsEnd; ++group)
        {
            auto* const end = InlineArray_End<EnclosedAreaBox>(group->boxes);
            for (auto* box = InlineArray_Begin<EnclosedAreaBox>(group->boxes); box < end; ++box)
            {
                if (box->gameRef)
                    box->isRemoved = 1;
            }
        }
    }

    if (level->script.isReplay && msg->type == kObjMsgSceneEnd)
        Replay_StopFlames(&level->script);

    if (msg->type == kObjMsgSceneAvatarRemoved)
    {
        auto* const end = InlineArray_End<LevelPlace>(level->places);
        for (auto* entry = InlineArray_Begin<LevelPlace>(level->places); entry < end; ++entry)
        {
            if (entry->avatar == object)
            {
                entry->avatar = nullptr;
                break;
            }
        }
    }

    Dialog_HandleMessage(level->dialogQueue, msg);

    if (msg->type == kObjMsgSceneAvatarRemoved)
    {
        if (Array* const avatars = world->scriptRequests.foundObjects)
        {
            for (auto** it = reinterpret_cast<Entity**>(avatars->begin); it < reinterpret_cast<Entity**>(avatars->end);)
            {
                if (*it == object)
                    Array_RemoveElement(avatars, it);
                else
                    ++it;
            }
        }
    }

    LevelDisplay* const display = level->display;
    if (display && msg->type == kObjMsgSceneAvatarRemoved)
    {
        ObjectHealthBadges_Remove(display->healthBadges, static_cast<Object*>(object));
        for (CrosshairCursor& cursor : display->cursors)
        {
            if (cursor.isShown && cursor.player == object)
            {
                cursor.isShown = 0;
                cursor.player = nullptr;
            }
        }
    }
}

// 0x825141B0. Makes the world's level block: its arrays, photo mode, replay script, vehicle params, indicators,
// multiplayer game, group callbacks, dialogs, HUD and time of day.
WorldLevel* WorldLevel_Create(GameWorld* world)
{
    constexpr int kTimeOfDayRecords = 4;
    constexpr uint32_t kTimeOfDayStride = 80;
    auto* const level = new WorldLevel{};
    InlineArray_Init(&level->vehicles, sizeof(Entity*), 50, 0);
    InlineArray_Init(&level->vehicleBlocks, sizeof(WorldEntityObject*), 100, 0);
    InlineArray_Init(&level->fliers, sizeof(WorldFlier), 20, 0);
    PhotoMode_Init(&level->photoMode, world);
    level->script.world = world;
    Replay_SetUpPlayback(&level->script);
    Replay_SetUpRecording(&level->script);
    level->poleWorld = world;
    InlineArray_Init(&level->poles, sizeof(LevelPole), 0, 0);
    level->vehicleParams.world = world;
    InlineArray_Init(&level->vehicleParams.tubes, sizeof(LevelTube), 0, 0);
    level->menuStack.world = world;
    for (UIScene*& scene : level->menuStack.scenes)
        scene = nullptr;
    level->menuStack.sceneCount = 0;
    level->menuStack.hiddenFrames = 0;
    VehicleParams_LoadAssets(&level->vehicleParams, world);
    level->waitedDialogId = -1;

    level->eventWorld = world;
    InlineArray_Init(&level->dialogEvents, sizeof(LevelElementDialogEventEntry), 4, 0);
    TownsfolkSpots& tubes = level->townsfolkSpots;
    tubes.world = world;
    tubes.isInGrid = 0;
    InlineArray_Init(&tubes.spots, sizeof(LevelTownsfolkSpot), 0, 0);
    InlineArray_Init(&tubes.madeSpots, sizeof(LevelTownsfolkSpot*), 0, 0);
    InlineArray_Init(&tubes.queuedMotions, sizeof(TownsfolkSpotMotion), 0, 0);
    LevelFillers& fillers = level->fillers;
    fillers.world = world;
    fillers.isInGrid = 0;
    fillers.countScale = 1.0f;
    level->boundsFound = 0;
    level->fillRequested = 0;
    level->boundsLow = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    fillers.usesPlayerPosition = 1;
    level->boundsHigh = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    fillers.stepsSinceQueued = 2;
    level->fillPosition = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    fillers.maxFillers = 50;
    InlineArray_Init(&fillers.regions, sizeof(LevelElementFillerRegionEntry), 0, 0);
    InlineArray_Init(&fillers.placedFillers, sizeof(PlacedFiller), 0, 0);
    InlineArray_Init(&fillers.queuedFillers, sizeof(FillerPlacement), 0, 0);
    level->hintPlayer = nullptr;
    level->hint.dialogId = 0;
    level->previousHint.dialogId = 0;
    level->hintTimer = 0.0f;

    AssetId id;
    NamedAssets_Find("scene_indicators", &id);
    for (AssetId& type : level->indicators.mapIconTextures)
        type = 0;
    HudIndicators_Init(&level->indicators, &id, world);
    LevelGame_Init(level, world);
    InlineArray_Init(&level->places, sizeof(LevelPlace), 0, 0);
    level->nextPlaceId = 1;

    const EnclosedAreaSurface groups[] = {
        {0, EnclosedArea_GetWaterSurface, nullptr, 1},
        {1, nullptr, EnclosedArea_GetThinAir, 0},
        {2, EnclosedArea_GetWaterIfHeightAsked, nullptr, 1},
        {3, nullptr, nullptr, 0},
    };
    for (const EnclosedAreaSurface& group : groups)
        *static_cast<EnclosedAreaSurface*>(InlineArray_Push(&world->enclosedAreaSurfaces)) = group;

    level->pusherWorld = world;
    InlineArray_Init(&level->keptPushers, sizeof(LevelPusher*), 0, 0);
    InlineArray_Init(&level->pushers, sizeof(LevelPusher*), 0, 0);
    world->messageCallback = WorldLevel_HandleMessage;
    level->dialogQueue = Dialog_CreateManager(world);
    level->display = LevelDisplay_Create(world);
    auto* const blocks = static_cast<LooseBlocks*>(Mem_AllocZeroed(sizeof(LooseBlocks)));
    blocks->world = world;
    InlineArray_Init(&blocks->blocks, sizeof(LooseBlockEntry), 0, 0);
    level->looseBlocks = blocks;
    auto* const queue = static_cast<CollectableQueue*>(Mem_AllocZeroed(sizeof(CollectableQueue)));
    queue->world = world;
    level->queuedCollectables = queue;
    level->unk4A7C = world;

    if (NamedAssets_Find("timeofdaysettings", &id))
    {
        void* const settings = Asset_Get(&id, 0);
        level->timeOfDayIndex = 1;
        if (world->assetId)
        {
            for (int i = 0; i < kTimeOfDayRecords; ++i)
            {
                if (Movie_SameAsset(world, static_cast<const uint8_t*>(settings) + i * kTimeOfDayStride))
                {
                    level->timeOfDayIndex = i;
                    break;
                }
            }
        }
        Asset_Release(settings);
    }
    else
    {
        level->timeOfDayIndex = 1;
    }

    TimeOfDay& time = level->timeOfDay;
    time.level = level;
    time.world = world;
    time.isRunning = 1;
    time.seconds = 43200.0f;
    time.lastSeconds = 43199.98828125f;
    time.rate = 120.0f;
    time.minuteTimer = 60.0f;
    world->cutscenePlayer->onActorSpawned = Cutscene_SpawnActorVehicle;
    return level;
}

namespace
{
// Takes the phantom of each Mem_Alloc'd entry out of the world, then frees the entries.
void FreePushers(InlineArray* entries, GameWorld* world)
{
    for (auto** it = InlineArray_Begin<LevelPusher*>(*entries);
         it < InlineArray_End<LevelPusher*>(*entries); ++it)
    {
        LevelPusher* const entry = *it;
        if (entry->phantom)
        {
            hkpWorld_RemovePhantom(world->physics.havokWorld, entry->phantom);
            hkReferencedObject_removeReference(entry->phantom);
            entry->phantom = nullptr;
        }
        Mem_Free(entry);
    }
    InlineArray_Free(entries);
}
} // namespace

// 0x82514610. Frees what WorldLevel_Create made; the block sets go with the last world loaded. The indicator types are
// let go from type 1, and each one's loaded flag is cleared one along.
void WorldLevel_Destroy(GameWorld* world, WorldLevel* level)
{
    constexpr int kIndicatorTypes = 200;
    InlineArray_Free(&level->vehicles);
    InlineArray_Free(&level->vehicleBlocks);
    InlineArray_Free(&level->fliers);
    PhotoMode_Shutdown(&level->photoMode);
    LevelScript& script = level->script;
    Replay_TearDownPlayback(&script);
    if (script.keepsHandles)
    {
        LevelScript_ReleaseRecording(&script);
        CompressionArena_UpdateReplaySaves(CompressionArena_GetInstance());
        if (script.thumbnail)
        {
            script.thumbnail->Release();
            script.thumbnail = nullptr;
        }
        if (script.unk8D8)
            Resource_UnbindAndRelease(&script.unk8D8);
        Mem_Free(script.notedAssets);
        Mem_Free(script.notedBundles);
        Mem_Free(script.notedStreamBundles);
        ChunkedArena_Free(&script.handleArena);
        if (script.replaySave)
            LevelScript_ReleaseReplaySave(&script);
        ScriptHandles_Destroy(&script.handles);
        if (AssetIdList* const ids = script.supportedScripts)
        {
            Mem_Free(ids->array);
            Mem_Free(ids);
        }
        script.keepsHandles = 0;
    }

    InlineArray_Free(&level->poles);
    LevelTubes& tubes = level->vehicleParams;
    for (auto* tube = InlineArray_Begin<LevelTube>(tubes.tubes);
         tube < InlineArray_End<LevelTube>(tubes.tubes); ++tube)
    {
        if (tube->body)
        {
            int32_t result = 0;
            hkpWorld_RemoveEntity(&result, tubes.world->physics.havokWorld, tube->body);
            hkReferencedObject_removeReference(tube->body);
            tube->body = nullptr;
        }
    }
    InlineArray_Free(&tubes.tubes);
    VehicleParams_ReleaseAssets(&tubes);
    InlineArray_Free(&level->places);
    LevelGame_Destroy(level, world);

    HudIndicators& indicators = level->indicators;
    for (int type = 1; type <= kIndicatorTypes; ++type)
    {
        HudIndicatorType& entry = indicators.types[type];
        if (entry.iconTexture)
        {
            Asset_Release(entry.iconTexture);
            entry.iconTexture = nullptr;
        }
        if (entry.arrowTexture)
        {
            Asset_Release(entry.arrowTexture);
            entry.arrowTexture = nullptr;
        }
        indicators.types[type].isLoaded = 0;
    }
    if (indicators.defaultArrowTexture)
    {
        Asset_Release(indicators.defaultArrowTexture);
        indicators.defaultArrowTexture = nullptr;
    }
    if (indicators.arrowShader)
        Resource_UnbindVertexShaderAndRelease(&indicators.arrowShader);
    if (indicators.levelSet)
    {
        HudIndicators_DestroySet(&indicators, indicators.levelSet);
        indicators.levelSet = nullptr;
    }
    if (indicators.sets)
    {
        Mem_Free(indicators.sets);
        indicators.sets = nullptr;
    }
    if (indicators.asset)
    {
        Asset_Release(const_cast<uint8_t*>(indicators.asset));
        indicators.asset = nullptr;
    }

    FreePushers(&level->keptPushers, level->pusherWorld);
    FreePushers(&level->pushers, level->pusherWorld);
    InlineArray_Free(&level->dialogEvents);
    TownsfolkSpots& areas = level->townsfolkSpots;
    InlineArray_Free(&areas.spots);
    for (auto** it = InlineArray_Begin<LevelTownsfolkSpot*>(areas.madeSpots);
         it < InlineArray_End<LevelTownsfolkSpot*>(areas.madeSpots); ++it)
        Mem_Free(*it);
    InlineArray_Free(&areas.madeSpots);
    InlineArray_Free(&areas.queuedMotions);
    InlineArray_Free(&level->fillers.regions);
    InlineArray_Free(&level->fillers.placedFillers);
    InlineArray_Free(&level->fillers.queuedFillers);
    level->previousHint.dialogId = 0;
    level->hint.dialogId = 0;
    level->hintPlayer = nullptr;

    int loaded = 0;
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.world)
            ++loaded;
    }
    if (loaded == 1)
    {
        for (const WorldSlot& slot : g_worldSlots)
        {
            if (slot.world == world)
            {
                GarageBlockSets_Unload();
                break;
            }
        }
    }

    if (level->timeOfDay.hourlyScales)
    {
        Asset_Release(const_cast<float*>(level->timeOfDay.hourlyScales));
        level->timeOfDay.hourlyScales = nullptr;
    }
    if (level->garage)
    {
        Garage_Destroy(level->garage);
        level->garage = nullptr;
    }
    if (DialogManager* const dialogs = level->dialogQueue)
    {
        if (dialogs->queue)
        {
            Dialog_ClearAll(dialogs);
            Mem_Free(dialogs->queue);
            dialogs->queue = nullptr;
        }
        for (uint32_t slot = 0; slot < 2; ++slot)
        {
            if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
            {
                DialogSpeechBox box{0xFFFFFFFF, 1, 0, {}};
                DialogSpeechBox_Hide(&box, player);
            }
        }
        Mem_Free(dialogs);
        level->dialogQueue = nullptr;
    }
    if (LevelDisplay* const display = level->display)
    {
        ObjectHealthBadges* const badges = display->healthBadges;
        InlineArray_Free(&badges->badges);
        Mem_Free(badges);
        if (display->unlockedBlocks)
        {
            Mem_Free(display->unlockedBlocks);
            display->unlockedBlocks = nullptr;
        }
        InlineArray_Free(&display->awardedVehicles);
        if (display->crosshairTexture)
        {
            Asset_Release(const_cast<TextureRecord*>(display->crosshairTexture));
            display->crosshairTexture = nullptr;
        }
        for (InfoPointView& view : display->infoPointViews)
        {
            if (view.cameraAdded)
            {
                CameraSystem_RemoveCamera(&view.camera);
                view.cameraAdded = 0;
            }
        }
        Mem_Free(display);
        level->display = nullptr;
    }
    if (LooseBlocks* const blocks = level->looseBlocks)
    {
        for (auto* entry = InlineArray_Begin<LooseBlockEntry>(blocks->blocks);
             entry < InlineArray_End<LooseBlockEntry>(blocks->blocks); ++entry)
        {
            entry->block->drawFlags |= 0x10;
            vehicleBlock_UnregisterAndFree(entry->block);
        }
        InlineArray_Free(&blocks->blocks);
        Mem_Free(blocks);
        level->looseBlocks = nullptr;
    }
    if (CollectableQueue* const queue = level->queuedCollectables)
    {
        for (uint32_t i = 0; i < queue->entryCount; ++i)
        {
            if (queue->entries[i].placements)
            {
                Mem_Free(queue->entries[i].placements);
                queue->entries[i].placements = nullptr;
            }
        }
        Mem_Free(queue);
        level->queuedCollectables = nullptr;
    }
    delete level;
}

// 0x82514128
void WorldLevel_OnStoppedStep(void* world)
{
    GameWorld* const w = static_cast<GameWorld*>(world);
    Entity* const avatar = static_cast<Entity*>(w->background);
    if (avatar && !avatar->removalLink.prev)
        avatar_UpdateModelLightTransforms(avatar);
    EntityNode_UpdateTreeModelLights(w->entityRoot, w);
}

// 0x821BDCE8. While a replay plays, updates every replay object's body; then steps the level's 0x1B34 block.
void WorldLevel_OnUpdateStart(void* world)
{
    WorldLevel* const level = static_cast<GameWorld*>(world)->level;
    LevelScript* const script = &level->script;
    if (script->isPlayingBack)
    {
        ReplayObjectCursor cursor{};
        for (ReplayObject* object = ReplayObjects_First(script, &cursor); object;
             object = ReplayObjects_Next(script, &cursor))
            ScriptHandleKind_UpdateReplayBody(object->kindId, script, object);
    }
    LevelPushers_Update(level);
}

// 0x8221CDD8. Frames the playing dialog line's camera, places the time-of-day fillers and sets the motion of the
// avatar parts queued at 0x4730; then steps the photo mode, the replay script and the full-viewport scene.
void WorldLevel_OnUpdateEnd(void* world)
{
    WorldLevel* const level = static_cast<GameWorld*>(world)->level;
    const DialogManager* const dialogs = level->dialogQueue;
    if (dialogs && !dialogs->isPaused && dialogs->queue)
    {
        auto* const dialog = reinterpret_cast<Dialog*>(RingQueue_Front(dialogs->queue));
        Array* const lines = dialog ? dialog->lines : nullptr;
        if (lines && dialog->lineIndex >= 0 && dialog->lineIndex < static_cast<int32_t>(Array_Count(lines)))
        {
            auto* const line = static_cast<DialogLine*>(Array_At(lines, static_cast<uint32_t>(dialog->lineIndex)));
            if (line && line->wasStarted)
                DialogCamera_FrameLine(line, dialog);
        }
    }
    LevelFillers_SpawnQueued(&level->fillers);

    TownsfolkSpots& parts = level->townsfolkSpots;
    for (auto* it = InlineArray_Begin<TownsfolkSpotMotion>(parts.queuedMotions);
         it < InlineArray_End<TownsfolkSpotMotion>(parts.queuedMotions);)
    {
        const auto* const avatar = static_cast<const Entity*>(parts.world->background);
        const void* const attachment = it->spot->follow;
        for (MovingPart* part = avatar->movingParts; part < avatar->movingPartsEnd; ++part)
        {
            if (part->attachment == attachment)
            {
                hkpRigidBody_SetMotionType(part->body, it->makesKeyframed ? 6 : 1, 1, 0);
                break;
            }
        }
        InlineArray_RemoveUnordered(&parts.queuedMotions, it);
    }

    PhotoMode_FlyCamera(&level->photoMode);
    LevelScript_UpdateBodyHandlePoses(&level->script);
    Replay_PlayRecords(&level->script);
    if (g_session.hasFirstPlayer)
    {
        if (UIScene* const scene = IngameView_GetFullViewportScene(g_app->layoutStack, g_session.players[0]))
        {
            if (scene->sceneIndex == kFullViewportBoggysGym)
                BoggysGym_FrameBoggy(scene);
            else if (scene->sceneIndex == kFullViewportCommonShop)
                CommonShop_FrameShopkeeper(scene);
        }
    }
    PlayerSights_Update();
}

// 0x822691F8. Plays the front cut camera with the world's scaled frame time, popping it once done; then steps the
// photo mode, the replay controls and the replay saves.
void WorldLevel_OnStateStep(void* world)
{
    GameWorld* const w = static_cast<GameWorld*>(world);
    CutCamQueue* const cutCams = w->cutCams;
    WorldLevel* const level = w->level;
    if (!cutCams->isHeld && cutCams->queue)
    {
        const auto* owner = static_cast<const GameWorld*>(cutCams->owner);
        const float frameTime = owner->clock.stopTime > 0.0f ? 0.0f : owner->clock.timeScale * g_frameTime;
        if (auto* const front = reinterpret_cast<CutCam*>(RingQueue_Front(cutCams->queue)))
        {
            CutCam_Update(front, frameTime);
            if (front->keyIndex == -2)
                CutCamQueue_PopFront(cutCams);
        }
    }
    PhotoMode_Update(&level->photoMode);
    Replay_UpdateControls(&level->script);
    CompressionArena_UpdateReplaySaves(CompressionArena_GetInstance());
}

namespace
{
constexpr uint32_t kTiledA8R8G8B8 = 0x28280186; // g_photoTexture's format, tiled

// Fills the texture with the middle of a picture that's at least as large, each of its pixels the mean of those it
// covers. Both have four bytes to a pixel.
void ShrinkPicture(uint8_t* dest, const XGTextureDesc& destDesc, const uint8_t* source, const XGTextureDesc& sourceDesc)
{
    const float ratio = std::min(static_cast<float>(sourceDesc.width) / static_cast<float>(destDesc.width),
                                 static_cast<float>(sourceDesc.height) / static_cast<float>(destDesc.height));
    const float left = (static_cast<float>(sourceDesc.width) - static_cast<float>(destDesc.width) * ratio) * 0.5f;
    const float top = (static_cast<float>(sourceDesc.height) - static_cast<float>(destDesc.height) * ratio) * 0.5f;
    const auto cover = [ratio](float start, uint32_t at, uint32_t size, uint32_t* first, uint32_t* last) {
        const float from = start + static_cast<float>(at) * ratio;
        *first = std::min(static_cast<uint32_t>(from), size - 1);
        *last = std::clamp(static_cast<uint32_t>(std::ceil(from + ratio)), *first + 1, size);
    };
    for (uint32_t y = 0; y < destDesc.height; ++y)
    {
        uint32_t firstRow = 0;
        uint32_t lastRow = 0;
        cover(top, y, sourceDesc.height, &firstRow, &lastRow);
        uint8_t* out = dest + size_t{destDesc.rowPitch} * y;
        for (uint32_t x = 0; x < destDesc.width; ++x, out += 4)
        {
            uint32_t firstColumn = 0;
            uint32_t lastColumn = 0;
            cover(left, x, sourceDesc.width, &firstColumn, &lastColumn);
            uint32_t sums[4] = {};
            for (uint32_t row = firstRow; row < lastRow; ++row)
            {
                const uint8_t* texel = source + size_t{sourceDesc.rowPitch} * row + size_t{firstColumn} * 4;
                for (uint32_t column = firstColumn; column < lastColumn; ++column, texel += 4)
                {
                    for (int32_t channel = 0; channel < 4; ++channel)
                        sums[channel] += texel[channel];
                }
            }
            const uint32_t count = (lastRow - firstRow) * (lastColumn - firstColumn);
            for (int32_t channel = 0; channel < 4; ++channel)
                out[channel] = static_cast<uint8_t>((sums[channel] + count / 2) / count);
        }
    }
}
}

// 0x825160B0. Copies the front buffer into the texture, shrunk if it's larger; false when there is none.
bool FrontBuffer_CopyToTexture(D3DTexture* texture)
{
    D3DDevice_BlockUntilIdle(g_device);
    D3DTexture* const front = g_device->frontBuffer;
    if (!front)
        return false;
    D3DResource_AddRef(front);
    XGTextureDesc frontDesc;
    D3DTexture_WriteLevel(front, 0, &frontDesc);
    D3DResource_Release(front);

    uint32_t baseSize = 0;
    D3DTexture copy;
    PostProcess_LargeBufferTexture(&copy, frontDesc.width, frontDesc.height, kTiledA8R8G8B8, 0, &baseSize);
    D3DDevice_Resolve(g_device, 0, nullptr, &copy, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);

    void* source = nullptr;
    void* dest = nullptr;
    uint32_t sourceLayout[3] = {};
    uint32_t destLayout[3] = {};
    D3DTexture_LockLevel(&copy, 0, 0, 0, &source, &sourceLayout[0], &sourceLayout[1], &sourceLayout[2]);
    D3DTexture_LockLevel(texture, 0, 0, 0, &dest, &destLayout[0], &destLayout[1], &destLayout[2]);
    XGTextureDesc destDesc;
    D3DTexture_WriteLevel(texture, 0, &destDesc);
    if (destDesc.width == frontDesc.width && destDesc.height == frontDesc.height)
    {
        const D3DRect rect{0, 0, static_cast<int32_t>(frontDesc.width), static_cast<int32_t>(frontDesc.height)};
        XGUntileSurface(dest, destDesc.rowPitch, nullptr, source,
                                      frontDesc.rowPitch / frontDesc.bytesPerBlock, frontDesc.heightInBlocks, &rect,
                                      frontDesc.bytesPerBlock);
    }
    else
    {
        XGTextureDesc copyDesc;
        D3DTexture_WriteLevel(&copy, 0, &copyDesc);
        ShrinkPicture(static_cast<uint8_t*>(dest), destDesc, static_cast<const uint8_t*>(source), copyDesc);
    }
    D3DResource_Unlock(texture, texture->baseAddressWord & ~0xFFFu, texture->mipAddressWord & ~0xFFFu);
    D3DResource_Unlock(&copy, copy.baseAddressWord & ~0xFFFu, copy.mipAddressWord & ~0xFFFu);
    return true;
}

// 0x82514080. Grabs the screen for the paused level script when it asks.
void WorldLevel_OnFrameEnd(void* world)
{
    // The Xbox doesn't check the world has a level block.
    LevelScript* const script = &static_cast<GameWorld*>(world)->level->script;
    if (!script->isRecording || script->isReplay || !script->wantsScreenGrab)
        return;
    FrontBuffer_CopyToTexture(&g_photoTexture);
    script->screenWasGrabbed = 1;
    script->wantsScreenGrab = 0;
}
