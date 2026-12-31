#include "game/path_mesh.h"

#include <cmath>
#include <cstring>

#include "core/asset_key.h"
#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/jobs.h"
#include "core/math.h"
#include "core/memory.h"
#include "game/asset_handlers.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_elements.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/worlds.h"
#include "libraries/path_engine.h"
#include "platform/platform.h"

PathErrorHandler g_pathErrorHandler;   // 0x82D9E7EC
PathEngineRootInterface* g_pathEngine; // 0x82E19968

namespace
{
template <class T>
T* CaffAt(uint32_t address)
{
    return reinterpret_cast<T*>(Caff_Pointer(address));
}

constexpr int32_t kShapeCount = 3;
constexpr int32_t kContextCount = 5;
constexpr int32_t kCostCount = 10;
constexpr int32_t kObstacleChunkSlot = 17; // chunk 23: the model's path obstacles
constexpr const char* kMeshAttributes[] = {"partitionTranslationTo3D", "true", nullptr};
constexpr const char kTokFormat[] = "tok"; // byte_82111AB8

// The square a shape of radius 1 has, as x,y pairs (unk_82105198).
constexpr int32_t kShapeSquare[8] = {-50, -50, -50, 50, 50, 50, 50, -50};

// The first three bytes against the tag, ignoring case, as the Xbox's strnicmp.
bool TagMatches(const uint8_t* data, const char* tag)
{
    for (int32_t i = 0; i < 3; ++i)
    {
        const int32_t a = data[i] & 0xDF;
        const int32_t b = static_cast<uint8_t>(tag[i]) & 0xDF;
        if (a != b)
            return false;
        if (!a)
            return true;
    }
    return true;
}

// A game point as the navigation takes it: z, x and y, scaled by 100 (w gets x).
Vec4 ToNavigation(const Vec4& v)
{
    return Vec4{v.z * 100.0f, v.x * 100.0f, v.y * 100.0f, v.x * 100.0f};
}

// The id of the preprocessed mesh asset, made from the world's own id the first time.
AssetId* PreprocessedMeshId(WorldNavigation* mesh)
{
    AssetId* const id = &mesh->preprocessedMeshAsset;
    if (!*id)
    {
        const AssetId world = mesh->world->assetId;
        *id = world;
        if (world)
            AssetId_SetType(id, AssetType_PathEnginePreprocess);
    }
    return id;
}

// The shapes asset's radii, finding "pathengine_shapes" when no asset is set.
const float* ShapesAssetRadii(WorldNavigation* mesh)
{
    if (!mesh->shapesAsset)
        NamedAssets_Find("pathengine_shapes", &mesh->shapesAsset);
    mesh->shapeRadii = static_cast<const float*>(Asset_Get(&mesh->shapesAsset, 0));
    return mesh->shapeRadii;
}

NavigationSetup* NewSetup()
{
    auto* const setup = static_cast<NavigationSetup*>(Mem_Alloc(sizeof(NavigationSetup)));
    if (setup)
        std::memset(setup, 0, sizeof(NavigationSetup));
    return setup;
}
} // namespace

// 0x8236E9B8. Assertions and fatal errors are answered with 2; the rest with 0.
int32_t PathErrorHandler::HandleError(const char* type, const char*, const char* const*)
{
    static const char* const kNames[] = {"Assertion", "Fatal"}; // off_82D99424
    return WorldChallenges_FindSortedName(2, kNames, type) != -1 ? 2 : 0;
}

// 0x8225BFD8. Seeds it with the milliseconds since boot when made.
PathEngineRootInterface* PathEngine_Get()
{
    if (g_pathEngine)
        return g_pathEngine;
    g_pathEngine = PathEngine_InitialiseAndObtainRootInterface(&g_pathErrorHandler);
    const int64_t elapsed = platform::QueryCounter() - g_bootTimestamp;
    const double milliseconds = static_cast<double>(elapsed) / (static_cast<double>(g_frameTimer) * 0.001);
    const auto seed = static_cast<int64_t>(static_cast<float>(milliseconds));
    PathEngineRootInterface_SeedRandom(g_pathEngine, static_cast<uint32_t>(seed));
    return g_pathEngine;
}

// 0x8236EFC0. Each of the three shapes is a square scaled by its radius.
void PathShapes_CreateFromRadii(NavigationSetup* setup, const float* radii)
{
    for (int32_t i = 0; i < kShapeCount; ++i)
    {
        PathEngineShape* shape = nullptr;
        if (PathEngineRootInterface* const root = PathEngine_Get())
        {
            int32_t coords[8];
            for (int32_t j = 0; j < 8; ++j)
                coords[j] = static_cast<int32_t>(static_cast<float>(kShapeSquare[j]) * radii[i]);
            shape = PathEngineRootInterface_NewShape(root, 4, coords);
        }
        setup->shapes[i] = shape;
    }
}

// 0x8236DF68. The context's ten costs.
void PathEngineContext_SetSurfaceCosts(PathEngineContext* context, const float* costs)
{
    for (int32_t i = 0; i < kCostCount; ++i)
        PathEngineContext_SetSurfaceCost(context, i, costs[i]);
}

// 0x8236E8D8. The shapes, obstacle sets, contexts and mesh, then the setup itself.
void NavigationSetup_Destroy(NavigationSetup* setup)
{
    for (PathEngineShape*& shape : setup->shapes)
    {
        if (shape)
        {
            PathEngineShape_Destroy(shape);
            shape = nullptr;
        }
    }
    for (PathEngineObstacleSet*& set : setup->obstacleSets)
    {
        if (set)
        {
            PathEngineObstacleSet_Destroy(set);
            set = nullptr;
        }
    }
    for (PathEngineContext*& context : setup->contexts)
    {
        if (context)
        {
            PathEngineContext_Destroy(context);
            context = nullptr;
        }
    }
    if (setup->mesh)
    {
        PathEngineMesh_Destroy(setup->mesh);
        setup->mesh = nullptr;
    }
    Mem_Free(setup);
}

// 0x822D7D00. A mesh asset as text: a "xml" or "tok" tag, the mesh, then "end" and padding, which the size leaves out.
uint8_t* PathMesh_ReadTextAsset(const AssetId* id, const char** format, int32_t* size)
{
    auto* const data = static_cast<uint8_t*>(Asset_Get(id, 0));
    if (!data)
    {
        *format = nullptr;
        return nullptr;
    }
    const auto total = static_cast<int32_t>(Asset_GetSize(data));
    if (total <= 0)
    {
        *format = nullptr;
        Asset_Release(data);
        return nullptr;
    }
    // With neither tag the Xbox leaves the format as the caller set it.
    if (TagMatches(data, "xml"))
        *format = "xml";
    else if (TagMatches(data, kTokFormat))
        *format = kTokFormat;
    const auto formatLength = static_cast<int32_t>(*format ? std::strlen(*format) : 0);

    const uint8_t* last = data + total - 1;
    int32_t padding = 0;
    if (!*last)
    {
        const uint8_t* bound = data + total - 3;
        do
        {
            if (bound < data)
                break;
            --last;
            ++padding;
            --bound;
        } while (!*last);
    }
    const int32_t tail = TagMatches(last - 2, "end") ? padding + 3 : 0;
    *size = total - formatLength - tail;
    return data;
}

// 0x822361E8. A shape from the record's points turned by the angle and scaled, about their average, which the
// centre gets.
PathEngineShape* avatar_NewRotatedPathShape(const int32_t* record, float angle, float scale, int32_t* centreX,
                                           int32_t* centreY)
{
    PathEngineRootInterface* const root = PathEngine_Get();
    const int32_t count = record[0];
    const auto* const points = CaffAt<const float>(static_cast<uint32_t>(record[1]));
    *centreX = 0;
    *centreY = 0;
    auto* const coords = static_cast<int32_t*>(Mem_Alloc(static_cast<uint32_t>(count) * 8));
    for (int32_t i = 0; i < count; ++i)
    {
        const float x = points[i * 2];
        const float y = points[i * 2 + 1];
        float s;
        float c;
        Math_SinCos(angle, &s, &c);
        const auto second = static_cast<int32_t>((c * y - s * x) * scale);
        const auto first = static_cast<int32_t>((s * y + c * x) * scale);
        coords[i * 2] = first;
        coords[i * 2 + 1] = second;
        *centreX += first;
        *centreY += second;
    }
    // The Xbox divides by a zero count too, which its divw survives.
    if (count)
    {
        *centreX /= count;
        *centreY /= count;
    }
    for (int32_t i = 0; i < count; ++i)
    {
        coords[i * 2] -= *centreX;
        coords[i * 2 + 1] -= *centreY;
    }
    PathEngineShape* const shape = PathEngineRootInterface_NewShape(root, count, coords);
    Mem_Free(coords);
    return shape;
}

// 0x8236E628. Moves the position by the offset at the height; true when it's still on the mesh.
bool NavigationSetup_OffsetPosition(const NavigationSetup* setup, PathEnginePosition* position, int32_t offsetX, int32_t offsetY,
                          float height)
{
    const float x = static_cast<float>(position->x) + static_cast<float>(offsetX);
    const float y = static_cast<float>(position->y) + static_cast<float>(offsetY);
    *position = NavigationSetup_FindPositionBelow(setup, Vec4{x, y, height, 0.0f});
    return position->cell > -1;
}

// 0x82396E10. Whether the preprocessed mesh asset is there.
bool PathMesh_HasMeshAsset(WorldNavigation* mesh)
{
    const AssetId* const id = PreprocessedMeshId(mesh);
    if (!*id)
        return false;
    AssetKey key(*id);
    return FileManager_Contains(&key, 0xFF);
}

// 0x82396EB8. The asset: a word, the three shape radii, the mesh as "tok", then for each shape its collision and
// pathfind preprocess blocks, each after its size. The setup goes again unless every shape took both.
int32_t PathMesh_LoadWithPreprocess(WorldNavigation* mesh)
{
    const AssetId* const id = PreprocessedMeshId(mesh);
    int32_t loaded = 1;
    PathEngineRootInterface* const root = PathEngine_Get();
    AssetKey key(*id);
    if (!FileManager_Contains(&key, 0xFF))
        return 0;
    auto* const asset = static_cast<uint8_t*>(Asset_Get(id, 0));
    if (!asset || !Asset_GetSize(asset))
        return 0;
    g_keepAliveOnAlloc = 1;
    const uint8_t* read = asset + 4;
    auto* const radii = static_cast<float*>(Mem_Alloc(kShapeCount * sizeof(float)));
    std::memcpy(radii, read, kShapeCount * sizeof(float));
    read += kShapeCount * sizeof(float);
    int32_t size;
    std::memcpy(&size, read, sizeof(size));
    read += sizeof(size);
    mesh->setup = NewSetup();
    mesh->setup->mesh = PathEngineRootInterface_LoadMesh(root, kTokFormat, read, size, kMeshAttributes);
    read += size;
    PathShapes_CreateFromRadii(mesh->setup, radii ? radii : ShapesAssetRadii(mesh));
    Mem_Free(radii);

    for (int32_t i = 0; i < kShapeCount; ++i)
    {
        std::memcpy(&size, read, sizeof(size));
        read += sizeof(size);
        if (!PathEngineRootInterface_IsCollisionDataValid(root, read, size))
        {
            loaded = 0;
            break;
        }
        PathEngineShape* const shape = mesh->setup->shapes[i];
        PathEngineMesh_LoadCollision(mesh->setup->mesh, shape, read, size);
        read += size;
        std::memcpy(&size, read, sizeof(size));
        read += sizeof(size);
        if (!PathEngineRootInterface_IsPathDataValid(root, read, size))
        {
            loaded = 0;
            break;
        }
        PathEngineMesh_LoadPathGraph(mesh->setup->mesh, shape, read, size);
        read += size;
    }
    Asset_Release(asset);
    if (loaded)
    {
        for (PathEngineShape* shape : mesh->setup->shapes)
        {
            const int32_t collision = PathEngineMesh_HasCollisionFor(mesh->setup->mesh, shape) == 1;
            loaded &= collision;
            const int32_t pathfind = PathEngineMesh_HasPathGraphFor(mesh->setup->mesh, shape) == 1;
            loaded &= pathfind;
        }
    }
    if (!loaded)
    {
        NavigationSetup_Destroy(mesh->setup);
        mesh->setup = nullptr;
    }
    g_keepAliveOnAlloc = 0;
    return loaded;
}

// 0x82396D08. The mesh alone, from a text asset.
int32_t PathMesh_LoadFromBuffer(WorldNavigation* mesh, const AssetId* id)
{
    PathEngineRootInterface* const root = PathEngine_Get();
    if (!root)
        return 0;
    const char* format = nullptr;
    int32_t size = 0;
    uint8_t* const data = PathMesh_ReadTextAsset(id, &format, &size);
    if (!data)
        return 0;
    mesh->setup = NewSetup();
    int32_t loaded = 0;
    if (mesh->setup)
    {
        const size_t skip = format ? std::strlen(format) : 0;
        mesh->setup->mesh = PathEngineRootInterface_LoadMesh(root, format, data + skip, size, kMeshAttributes);
        loaded = 1;
    }
    Asset_Release(data);
    return loaded;
}

// 0x82396668. Five contexts and five obstacle sets; the first three contexts take the sets, the second all but one.
void WorldNavigation_CreateContexts(WorldNavigation* mesh)
{
    NavigationSetup* const setup = mesh->setup;
    for (PathEngineContext*& context : setup->contexts)
        context = PathEngineMesh_NewContext(setup->mesh);
    for (PathEngineObstacleSet*& set : setup->obstacleSets)
        set = PathEngineMesh_NewObstacleSet(setup->mesh);
    for (int32_t index : {1, 2, 3, 4, 0})
        PathEngineContext_AddObstacleSet(setup->contexts[0], setup->obstacleSets[index]);
    for (int32_t index : {1, 3, 4, 0})
        PathEngineContext_AddObstacleSet(setup->contexts[1], setup->obstacleSets[index]);
    for (int32_t index : {1, 2, 3, 4, 0})
        PathEngineContext_AddObstacleSet(setup->contexts[2], setup->obstacleSets[index]);
    if (mesh->contextTable)
    {
        for (int32_t i = 0; i < kContextCount; ++i)
            PathEngineContext_SetSurfaceCosts(setup->contexts[i], mesh->contextCosts[i]);
    }
}

// 0x823965F0. A missing or zero id leaves the context without costs.
void WorldContexts_LoadContext(WorldNavigation* mesh, const AssetId* id, int32_t index)
{
    mesh->contextCosts[index] = id && *id ? static_cast<const float*>(Asset_Get(id, 0)) : nullptr;
}

// 0x82395F38. meshOwner gets the world's 0x9C0 job, which World_Create hands in as mesh.
void WorldContexts_Init(WorldNavigation* mesh, GameWorld* world)
{
    AssetId id = 0;
    mesh->contextTable = NamedAssets_Find("contexttable", &id) ? static_cast<const uint32_t*>(Asset_Get(&id, 0)) : nullptr;
    if (mesh->contextTable)
    {
        for (int32_t i = 0; i < kContextCount; ++i)
            WorldContexts_LoadContext(mesh, mesh->contextTable + i, i);
    }
    else
    {
        for (const float*& costs : mesh->contextCosts)
            costs = nullptr;
    }
    mesh->world = world;
    mesh->shapeRadii = nullptr;
    mesh->isPreprocessed = 0;
    mesh->meshAsset = 0;
    mesh->preprocessedMeshAsset = 0;
    mesh->shapesAsset = 0;
    mesh->queriesDone = 1;
    InlineArray_Init(&mesh->findQueries, sizeof(PathFindQuery), 4, 0);
    InlineArray_Init(&mesh->stepQueries, sizeof(PathStepQuery), 10, 0);
    mesh->meshOwner = &world->navigation;
    InlineArray_Init(&mesh->links, sizeof(NavigationLink), 0, 0);
}

// 0x82396070. Loads the preprocessed mesh, else the text one, then makes the contexts.
void PathMesh_Init(WorldNavigation* mesh, GameWorld* world)
{
    mesh->world = world;
    if (!mesh->meshAsset)
        return;
    PathEngine_Get();
    if (PathMesh_HasMeshAsset(mesh))
        mesh->isPreprocessed = PathMesh_LoadWithPreprocess(mesh);
    if (!mesh->isPreprocessed)
        PathMesh_LoadFromBuffer(mesh, &mesh->meshAsset);
    if (!mesh->setup)
        return;
    WorldNavigation_CreateContexts(mesh);
    if (!mesh->isPreprocessed)
        PathShapes_CreateFromRadii(mesh->setup, ShapesAssetRadii(mesh));
}

// 0x82396970. Each attachment's chunk 23 obstacles become agents in the fifth context at every frame of it, children
// first; skinned attachments are skipped. The Xbox passes the instance's attachments.
void WorldNavigation_AddModelObstacles(WorldNavigation* mesh, ModelInstance* instance)
{
    for (int32_t a = 0; a < instance->attachmentCount; ++a)
    {
        const ModelInstanceAttachment& attachment = instance->attachments[a];
        ModelInstance* const child = attachment.instance;
        const auto* const chunks = CaffAt<const ModelChunks>(child->asset->parts);
        const auto* const obstacles = static_cast<const int32_t*>(chunks->chunks[kObstacleChunkSlot]);
        WorldNavigation_AddModelObstacles(mesh, child);
        if (ModelInstance_GetBoneCount(reinterpret_cast<void**>(child)) > 0 || !obstacles || !obstacles[0])
            continue;
        const int32_t count = obstacles[0];
        const auto frames = static_cast<int32_t>(attachment.lastFrame - attachment.firstFrame) + 1;
        for (int32_t f = 0; f < frames; ++f)
        {
            const int32_t* record = obstacles + 1;
            for (int32_t o = 0; o < count; ++o)
            {
                const Matrix44& frame = attachment.firstFrame[f];
                float angles[3];
                Euler_FromMatrixNormalized(angles, frame);
                const Vec4* const r = frame.r;
                const float scaleZ = std::sqrt(r[0].z * r[0].z + r[1].z * r[1].z + r[2].z * r[2].z);
                const Vec4 translation = r[3];
                PathEnginePosition position = NavigationSetup_FindPositionBelow(mesh->setup, ToNavigation(translation));
                if (position.cell <= -1)
                    break;
                int32_t centreX;
                int32_t centreY;
                PathEngineShape* const shape = avatar_NewRotatedPathShape(record, -angles[1], scaleZ, &centreX, &centreY);
                NavigationSetup_OffsetPosition(mesh->setup, &position, centreX, centreY, translation.y * 100.0f);
                if (shape && position.cell > -1)
                {
                    PathEngineAgent* const agent = PathEngineMesh_NewAgent(mesh->setup->mesh, shape, &position);
                    PathEngineContext_AddAgent(mesh->setup->contexts[4], agent);
                }
                record += 2 * (record[0] + 1);
            }
        }
    }
}

// 0x82396898. Destroys the fifth context's agents, then the context.
void WorldNavigation_DestroyObstacleContext(WorldNavigation* mesh)
{
    PathEngineContext* const context = mesh->setup->contexts[4];
    if (!context)
        return;
    while (PathEngineContext_GetAgentCount(context))
    {
        PathEngineAgent* const agent = PathEngineContext_GetAgent(context, 0);
        PathEngineContext_RemoveAgent(context, agent);
        PathEngineObject_Destroy(PathEngineAgent_GetShape(agent));
        PathEngineAgent_Destroy(agent);
    }
    PathEngineContext_Destroy(context);
    mesh->setup->contexts[4] = nullptr;
}

// 0x82396280. Without a preprocess the avatar's obstacles go into the mesh and the shapes are preprocessed; then the
// first four contexts get -1 for every connection.
void WorldNavigation_FinishMesh(WorldNavigation* mesh)
{
    NavigationSetup* const setup = mesh->setup;
    if (!setup)
        return;
    if (!mesh->isPreprocessed)
    {
        const auto* const avatar = static_cast<const Entity*>(mesh->world->background);
        WorldNavigation_AddModelObstacles(mesh, reinterpret_cast<ModelInstance*>(avatar->model));
        PathEngineMesh_BurnInContext(setup->mesh, setup->contexts[4]);
    }
    WorldNavigation_DestroyObstacleContext(mesh);
    if (!mesh->isPreprocessed)
    {
        for (PathEngineShape* shape : setup->shapes)
        {
            PathEngineMesh_BuildCollision(setup->mesh, shape, 0);
            PathEngineMesh_BuildPathGraph(setup->mesh, shape, 0);
        }
    }
    const int32_t connections = PathEngineMesh_GetConnectionCount(setup->mesh);
    for (int32_t i = 0; i < 4; ++i)
    {
        for (int32_t k = 0; k < connections; ++k)
            PathEngineContext_SetConnectionPenalty(setup->contexts[i], k, -1);
    }
    PathEngineMesh_ReleaseBuildData(setup->mesh);
}

// 0x82271870. With renumber set, the owner's index is cleared if it still names the item and the items after it
// get their new indices; the Xbox removes from a null list for kinds past 4.
void WorldNavigation_RemoveQuery(WorldNavigation* mesh, PathQueryBase* item, int32_t renumber)
{
    InlineArray* list = nullptr;
    if (static_cast<uint32_t>(item->kind) < 2)
        list = &mesh->findQueries;
    else if (static_cast<uint32_t>(item->kind) < 5)
        list = &mesh->stepQueries;

    int32_t index = -1;
    if (renumber)
    {
        index = static_cast<int32_t>((reinterpret_cast<uint8_t*>(item) - list->data) / list->elementSize);
        if (*item->ownerIndex == index)
            *item->ownerIndex = -1;
    }
    if (item->ignoredNavigations)
    {
        Mem_Free(item->ignoredNavigations);
        item->ignoredNavigations = nullptr;
    }
    InlineArray_Remove(list, item);
    if (renumber)
    {
        for (int32_t i = index; i < list->count; ++i)
            *reinterpret_cast<PathQueryBase*>(list->data + list->elementSize * i)->ownerIndex = i;
    }
}

// 0x82396178. Drops both item lists and the mesh; PathEngine goes too unless the world's slot is still loaded.
void WorldNavigation_Destroy(WorldNavigation* mesh)
{
    while (mesh->stepQueries.data < mesh->stepQueries.end)
        WorldNavigation_RemoveQuery(mesh, reinterpret_cast<PathQueryBase*>(mesh->stepQueries.data), 0);
    while (mesh->findQueries.data < mesh->findQueries.end)
        WorldNavigation_RemoveQuery(mesh, reinterpret_cast<PathQueryBase*>(mesh->findQueries.data), 0);
    if (mesh->setup)
    {
        NavigationSetup_Destroy(mesh->setup);
        mesh->setup = nullptr;
    }
    if (mesh->meshAsset)
    {
        bool loaded = false;
        for (const WorldSlot& slot : g_worldSlots)
        {
            if (slot.world == mesh->world)
            {
                loaded = slot.requestKey != 0;
                break;
            }
        }
        if (!loaded)
        {
            if (g_pathEngine)
                PathEngineRootInterface_DestroyAllObjects(g_pathEngine);
            PathEngine_Shutdown();
            g_pathEngine = nullptr;
        }
    }
    mesh->world = nullptr;
}
