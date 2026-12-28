#include "game/background.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

#include "assets/asset_data.h"
#include "core/asset_key.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/io/asset_database.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/actuator.h"
#include "game/animation.h"
#include "game/asset_handlers.h"
#include "game/avatar_bodies.h"
#include "game/avatar_step.h"
#include "game/display.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_elements.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/model_textures.h"
#include "game/multiplayer.h"
#include "game/object_grid.h"
#include "game/player_camera.h"
#include "game/scene_control_common.h"
#include "game/state_common.h"
#include "game/state_util.h"
#include "game/vehicle_messages.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "libraries/havok.h"

using actor_state::Random;

namespace
{
constexpr int kLinesSlot = 4; // ModelChunks 0x10
constexpr int kSphereSlot = 10; // 0x28
constexpr int kPatchesSlot = 15; // 0x3C
constexpr int kReverbZonesSlot = 16; // 0x40

constexpr float kHalfPi = 1.5707964f;
constexpr float kPi = 3.1415927f;
constexpr double kAlmostHalf = 0.49999999; // dbl_82109918

struct BackgroundKindMessage : WorldMessage // Scene_Replay_Create_Functional
{
    int32_t replayKind; // 0x04, the kind of replay object to make for it
};

ModelInstance* Model(const Entity* entity)
{
    return reinterpret_cast<ModelInstance*>(entity->model);
}

// The chunk in the slot of the model's asset, or null.
template <typename T>
const T* Chunk(const ModelInstance* model, int slot)
{
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
    return static_cast<const T*>(chunks->chunks[slot]);
}

Vec4 Low(const Vec4& a, const Vec4& b)
{
    return Vec4{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z), std::min(a.w, b.w)};
}

Vec4 High(const Vec4& a, const Vec4& b)
{
    return Vec4{std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z), std::max(a.w, b.w)};
}

// The nearest whole numbers to the value less, and plus, almost a half.
int32_t Below(float value)
{
    return static_cast<int32_t>(static_cast<float>(std::nearbyint(value - kAlmostHalf)));
}

int32_t Above(float value)
{
    return static_cast<int32_t>(static_cast<float>(std::nearbyint(value + kAlmostHalf)));
}

// The texels of a texture's rectangle, up to but not including x1 and y1.
struct TexelRange
{
    int32_t x0;
    int32_t y0;
    int32_t x1;
    int32_t y1;
    int32_t width;
    uint32_t format;
};

TexelRange Texels(const float* low, const float* high, const TextureAsset* asset)
{
    const int32_t width = asset->width;
    const int32_t height = asset->height;
    return TexelRange{Below(low[0] * static_cast<float>(width)),
                      Below(low[1] * static_cast<float>(height)),
                      std::min(Above(high[0] * static_cast<float>(width)), width),
                      std::min(Above(high[1] * static_cast<float>(height)), height),
                      width,
                      asset->format};
}

void AddReverbZones(WorldReverb* block, const ModelInstance* model, ModelInstanceAttachment* attachment)
{
    const auto* const chunk = Chunk<uint8_t>(model, kReverbZonesSlot);
    if (!chunk)
        return;
    int32_t count;
    std::memcpy(&count, chunk, sizeof(count));
    const uint8_t* zone = chunk + sizeof(count);
    for (int32_t i = 0; i < count; ++i)
    {
        // An attachment starts with what a ReverbZoneFollow has: its model and its first and last frames.
        *static_cast<ReverbZoneEntry*>(InlineArray_Push(&block->zones)) =
            ReverbZoneEntry{reinterpret_cast<ReverbZone*>(const_cast<uint8_t*>(zone)),
                            reinterpret_cast<ReverbZoneFollow*>(attachment)};
        zone += zone[4];
    }
}

const void* Patches(const ModelInstance* model)
{
    return Chunk<void>(model, kPatchesSlot);
}
} // namespace

// 0x822BAC98
const AvatarClass* Background_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = Background_GetSize;
        table.init = Background_Init;
        table.destroy = Background_Destroy;
        table.handleMessage = Background_HandleMessage;
        table.step = Background_Slot5;
        table.stepAfterPhysics = Background_Slot6;
        return table;
    }();
    return &objectClass;
}

// 0x822BAC80
void Background_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(BackgroundParams);
}

// 0x822BAD28
int32_t Background_Init(Object* object, const ObjCreateParams* createParams)
{
    constexpr uint32_t kFlags = 0x4000 | 0x80 | 0x10 | 8; // drawFlags
    constexpr int32_t kAssetMeshChunk = 5;                // HavokAsset::loaderKind
    constexpr uint32_t kGraphFlag80000000 = 0x80000000;
    constexpr uint32_t kGraphFlag8000000 = 0x8000000;
    constexpr AssetId kNone = 0; // dword_82108278
    auto* const entity = reinterpret_cast<Entity*>(object);
    const auto* const params = static_cast<const BackgroundParams*>(createParams);
    ModelInstance* const model = Model(entity);
    if (!model || !model->asset)
        return 0;

    Entity_AC0Background& own = entity->background;
    auto* const world = reinterpret_cast<GameWorld*>(Caff_Pointer(params->worldAddress));
    entity->drawFlags |= kFlags;
    own.boundsBelow = params->boundsBelow;
    own.boundsAbove = params->boundsAbove;
    std::copy_n(params->tint, 3, model->renderGraph->backgroundTint);
    model->renderGraph->backgroundTint[3] = 1.0f;
    world->background = entity;

    HavokAsset* const asset = entity->havokAsset;
    void* const shape = asset->loaderKind == kAssetMeshChunk
                            ? HavokAsset_LoadMeshChunkShape(asset, HavokAsset_FindMeshChunk(asset))
                            : static_cast<void*>(Caff_Pointer(asset->mainObject));
    if (shape)
    {
        entity->rigidBody = RigidBody_CreateFixed(static_cast<const HavokReferencedObject*>(shape), entity,
                                               params->friction, params->restitution, Vec4{},
                                               Vec4{0.0f, 0.0f, 0.0f, 1.0f}); // kDefaultRotation
        entity->shape = shape;
    }
    Background_GetClass_callback_helper(entity, world);
    if (Background_GetClass_callback_helper_822BB230(model ? &model->assetId : &kNone, &params->modelList))
    {
        g_backgroundSkipsColourClear = 1;
        own.skipsColourClear = 1;
    }
    entity->drawFlags |= 1;
    entity->keepsGridBox = 1;
    entity->gridEntry.skipsAutoUpdate = 1;
    entity->unkA7C = 1;
    if (g_isOnline)
        ++entity->noCarryCount;
    world->drawsShadowTiles = 1;
    model->renderGraph->flags |= kGraphFlag80000000;
    model->renderGraph->flags &= ~kGraphFlag8000000;
    for (int32_t i = 0; i < model->attachmentCount; ++i)
    {
        if (const ModelInstance* const attached = model->attachments[i].instance)
            attached->renderGraph->flags &= ~kGraphFlag8000000;
    }
    own.fixesBodies = 0;
    return 1;
}

// 0x822BAF58
void Background_Destroy(Object* object)
{
    Entity_AC0Background& own = reinterpret_cast<Entity*>(object)->background;
    if (own.skipsColourClear)
    {
        g_backgroundSkipsColourClear = 0;
        own.skipsColourClear = 0;
    }
}

// 0x821B3B20
void Background_HandleMessage(Object* object, void* message)
{
    constexpr int32_t kReplayKind = 5;
    constexpr uint32_t kListensToBodies = 1; // collisionFlags
    constexpr uint32_t kFlag4 = 4;
    auto* const entity = reinterpret_cast<Entity*>(object);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarEscapedBackground:
        return;
    case kObjMsgAvatarSceneInsert:
        entity->collisionFlags |= kListensToBodies | kFlag4;
        avatar_HandleMessage(object, message);
        Banjobg_GetClass_callback_helper_822BB328(entity, static_cast<const WorldMessageWorld*>(message)->world);
        return;
    case kVehicleMsgSceneReplayCreateFunctional:
        static_cast<BackgroundKindMessage*>(message)->replayKind = kReplayKind;
        return;
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == entity)
        {
            GameWorld* const world = entity->world;
            world->background = nullptr;
            if (ModelInstance* const model = Model(entity))
                Banjobg_util(model, world);
            for (auto* entry = InlineArray_Begin<ScatterPatch>(world->scatterPatches);
                 entry < InlineArray_End<ScatterPatch>(world->scatterPatches);)
            {
                if (entry->entity != entity)
                {
                    ++entry;
                    continue;
                }
                Banjobg_util_8238DA10(entry);
                InlineArray_Remove(&world->scatterPatches, entry);
            }
        }
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x8221B9E0
void Background_Slot5(Entity* entity, GameWorld* world)
{
    Common_util_82218BA0(entity);
    avatar_util_8221AB58(entity, world);
    avatar_util_822165E0(entity);
    Common_util_8221A8A0(entity);
    avatar_util_82349728(&entity->movingPartList, entity->world);
    avatar_util_82219660(entity);
    avatar_util_82218CD8(entity);
}

// 0x82260FA0
void Background_Slot6(Entity* entity, GameWorld* world)
{
    constexpr size_t kSystems[2] = {1, 14}; // the manager's 0x30 and 0x64
    avatar_Slot6(entity, world);
    const float time = world->clock.time;
    const float step = scene_control::WorldStep(world);
    if (const EffectManager* const manager = world->effectManager)
    {
        for (const size_t index : kSystems)
        {
            if (EffectSystem* const system = manager->systems[index])
                system->vf4(time, step, world);
        }
    }
    Entity_AC0Background& own = entity->background;
    if (own.fixesBodies)
    {
        avatar_MakeAllBodiesFixed(entity);
        own.fixesBodies = 0;
    }
}

// 0x822BAF80
void Background_GetClass_callback_helper(Entity* entity, GameWorld* world)
{
    constexpr uint8_t kBox = 2; // a model sphere list's kind
    constexpr float kBeyond = 100.0f;
    Vec4 low{};
    Vec4 high{};
    avatar_util_821C1CC8(entity->rigidBody, &low, &high);
    const auto* const end = InlineArray_End<Entity_744>(entity->bodyPartList);
    for (const auto* entry = InlineArray_Begin<Entity_744>(entity->bodyPartList); entry < end; ++entry)
    {
        if (!entry->body)
            continue;
        Vec4 bodyLow{};
        Vec4 bodyHigh{};
        Common_util_82216F80(entry->body, &bodyLow, &bodyHigh);
        low = Low(low, bodyLow);
        high = High(high, bodyHigh);
    }

    Vec4 modelLow{};
    Vec4 modelHigh{};
    bool found = false;
    if (const auto* const list = Chunk<uint8_t>(Model(entity), kSphereSlot))
    {
        for (const uint8_t* shape = list + 8;; shape += shape[1])
        {
            if (shape[0] == kBox)
            {
                float corners[6];
                std::memcpy(corners, shape + 0xC, sizeof(corners));
                modelLow = Low(modelLow, Vec4{corners[0], corners[1], corners[2], 0.0f});
                modelHigh = High(modelHigh, Vec4{corners[3], corners[4], corners[5], 0.0f});
                found = true;
            }
            if (!shape[1])
                break;
        }
    }
    const Vec4 boxLow = found ? Low(modelLow, low) : low;
    const Vec4 boxHigh = found ? High(modelHigh, high) : high;
    Background_util_8238BA98(&world->bounds, &boxLow, &boxHigh);
    world->bounds.hasGridBounds = 1;

    // The Xbox writes both through bounds's address, leaving their w alone.
    const Entity_AC0Background& own = entity->background;
    world->lowCorner.x = low.x - own.boundsBelow - kBeyond;
    world->lowCorner.y = low.y - own.boundsBelow - kBeyond;
    world->lowCorner.z = low.z - own.boundsBelow - kBeyond;
    world->highCorner.x = high.x + own.boundsAbove + kBeyond;
    world->highCorner.y = high.y + own.boundsAbove + kBeyond;
    world->highCorner.z = high.z + own.boundsAbove + kBeyond;
}

// 0x822BB230
bool Background_GetClass_callback_helper_822BB230(const AssetId* model, const AssetId* list)
{
    if (!list || !*list)
        return false;
    const AssetKey key(*list);
    if (!FileManager_Contains(&key, kAssetDatabaseAny))
        return false;
    auto* const ids = static_cast<const AssetId*>(Asset_Get(list, 0));
    if (!ids)
        return false;
    bool found = false;
    const AssetId* id = ids;
    do
    {
        found = Movie_SameAsset(model, id);
        ++id;
    } while (!found && *id);
    Asset_Release(const_cast<AssetId*>(ids));
    return found;
}

// 0x823D4B20
const AvatarClass* Banjobg_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = Background_GetSize;
        table.init = ObjectClass_ReturnOne;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = Banjobg_HandleMessage;
        table.step = Background_Slot5;
        table.stepAfterPhysics = Background_Slot6;
        return table;
    }();
    return &objectClass;
}

// 0x821B3C28
void Banjobg_HandleMessage(Object* object, void* message)
{
    constexpr uint32_t kSegmentProperty = 0x2019; // a rope segment's
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kVehicleMsgShouldApplyContainerEffect)
    {
        auto* const effect = static_cast<VehicleMessageContainerEffect*>(message);
        void* const body = effect->body;
        if (!body)
            return;
        if (!HavokEntity_HasProperty(body, kSegmentProperty))
        {
            const void* const shape = HavokEntity_Shape(body);
            if (!shape)
                return;
            // unk_82DA49C0, Havok's identity transform.
            const Matrix44 identity{
                {{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {}}};
            Vec4 aabb[2];
            HavokShape_GetAabb(shape, &identity, 0.0f, aabb);
            const float x = aabb[0].x - aabb[1].x;
            const float y = aabb[0].y - aabb[1].y;
            const float z = aabb[0].z - aabb[1].z;
            if (x * x + y * y + z * z <= effect->maxSizeSq)
                return;
        }
        effect->shouldApply = 0;
        return;
    }
    if (type == kObjMsgAvatarSceneInsert)
        Banjobg_GetClass_callback_helper_82541D70(reinterpret_cast<Entity*>(object));
    Background_HandleMessage(object, message);
}

// 0x82541D70
int32_t Banjobg_GetClass_callback_helper_82541D70(Entity* entity)
{
    const auto* const lines = Chunk<BackgroundLines>(Model(entity), kLinesSlot);
    if (!lines)
        return 0;
    const auto* const entries = reinterpret_cast<const BackgroundLine*>(Caff_Pointer(lines->linesAddress));
    for (int32_t i = 0; i < lines->lineCount; ++i)
    {
        const BackgroundLine& line = entries[i];
        const auto* const points = reinterpret_cast<const BackgroundLinePoint*>(Caff_Pointer(line.pointsAddress));
        const int32_t room = line.pointCount + 1;
        auto* const polyline = static_cast<LevelPole*>(
            InlineArray_PushZeroed(&entity->world->level->poles));
        polyline->points = static_cast<LevelPolePoint*>(
            Mem_AllocZeroed(static_cast<uint32_t>(sizeof(LevelPolePoint) * room)));
        polyline->kind = points->poleKind;
        polyline->unk34 = std::fabs(points->unk28);
        polyline->radius = points->radius;
        polyline->pointCapacity = room;
        polyline->unk3C = 1;

        float angles[3] = {};
        Vec4 end{};
        for (int32_t j = 0; j < line.pointCount; ++j)
        {
            if (polyline->pointCount < polyline->pointCapacity)
                ++polyline->pointCount;
            const BackgroundLinePoint& point = points[j];
            const Vec4 position{point.position[0], point.position[1], point.position[2], 0.0f};
            end = actor_state::Add(position,
                                   Common_util_82234CA8(point.angles, Vec4{0.0f, point.length, 0.0f, 0.0f})); // v72
            angles[1] = point.yaw;
            Polyline_SetPoint(polyline, j, &position, angles);
        }
        if (polyline->pointCount < polyline->pointCapacity)
            ++polyline->pointCount;
        Polyline_SetPoint(polyline, line.pointCount, &end, angles);

        const float radius = polyline->radius;
        const Vec4 extent{radius, radius, radius, radius};
        polyline->lowCorner = actor_state::Minus(polyline->points[0].position, extent);
        polyline->highCorner = actor_state::Add(polyline->points[0].position, extent);
        for (int32_t j = 1; j < polyline->pointCount; ++j)
        {
            polyline->lowCorner = Low(polyline->lowCorner, actor_state::Minus(polyline->points[j].position, extent));
            polyline->highCorner = High(polyline->highCorner, actor_state::Add(polyline->points[j].position, extent));
        }
    }
    return 1;
}

// 0x822BB328
void Banjobg_GetClass_callback_helper_822BB328(Entity* entity, GameWorld* world)
{
    TreeNode_RemovePromoteChildren(&entity->node);
    ModelInstance* const model = Model(entity);
    if (const void* const patches = Patches(model))
        Banjobg_GetClass_callback_helper_8238BC00(world, patches, entity, Vec4{});
    for (int32_t i = 0; i < model->attachmentCount; ++i)
    {
        const ModelInstanceAttachment& attachment = model->attachments[i];
        if (!attachment.instance)
            continue;
        if (const void* const patches = Patches(attachment.instance))
            Banjobg_GetClass_callback_helper_8238BC00(world, patches, entity, attachment.firstFrame->r[3]);
    }
    AddReverbZones(&world->reverb, model, nullptr);
    Banjobg_GetClass_callback_helper_82399778(&world->reverb, model);

    TownsfolkSpots* const spots = &world->level->townsfolkSpots;
    SeatLocators_RegisterForNode(spots, model, nullptr);
    SeatLocators_RegisterRecursive(spots, model);
}

// 0x82399778
void Banjobg_GetClass_callback_helper_82399778(WorldReverb* block, ModelInstance* model)
{
    for (int32_t i = 0; i < model->attachmentCount; ++i)
    {
        ModelInstanceAttachment* const attachment = &model->attachments[i];
        AddReverbZones(block, attachment->instance, attachment);
        Banjobg_GetClass_callback_helper_82399778(block, attachment->instance);
    }
}

// 0x8238BC00
void Banjobg_GetClass_callback_helper_8238BC00(GameWorld* world, const void* patches, Entity* entity,
                                               const Vec4& offset)
{
    constexpr float kMostAcross = 16.0f;
    constexpr float kGap = 0.1f;
    const int32_t count = *static_cast<const int32_t*>(patches);
    const auto* patch =
        reinterpret_cast<const BackgroundPatch*>(static_cast<const uint8_t*>(patches) + sizeof(int32_t));
    for (int32_t i = 0; i < count; ++i, ++patch)
    {
        const float size = patch->itemSpacing * kMostAcross;
        const Vec4 low = actor_state::Add(Vec4{patch->low[0], patch->low[1], patch->low[2], 0.0f}, offset);
        const Vec4 high = actor_state::Add(Vec4{patch->high[0], patch->high[1], patch->high[2], 0.0f}, offset);
        const int32_t rows = Above((high.z - low.z) / size);
        const int32_t columns = Above((high.x - low.x) / size);
        int32_t first = 1;
        for (int32_t row = 0; row < rows; ++row)
        {
            for (int32_t column = 0; column < columns; ++column)
            {
                Vec4 partLow = low;
                partLow.z += static_cast<float>(row) * size;
                partLow.x += static_cast<float>(column) * size;
                Vec4 partHigh = partLow;
                partHigh.y = high.y;
                partHigh.x = column == columns - 1 ? high.x : size - kGap + partLow.x;
                partHigh.z = row == rows - 1 ? high.z : size - kGap + partLow.z;
                if (Banjobg_GetClass_callback_helper_8238C358(world, patch, entity, first, partLow, partHigh, offset))
                    first = 0;
            }
        }
    }
}

// 0x8238C358
int32_t Banjobg_GetClass_callback_helper_8238C358(GameWorld* world, const BackgroundPatch* patch,
                                                  Entity* entity, int32_t first, const Vec4& low, const Vec4& high,
                                                  const Vec4& offset)
{
    constexpr int32_t kMostItems = 2048;
    constexpr float kTurns[4] = {0.0f, kHalfPi, kPi, 4.712389f};
    constexpr uint32_t kMostLevels = 8;
    constexpr float kLimited = 0.39999998f; // how often a draw has to pass it for its item to have a least level
    constexpr uint32_t kItemLimited = 0x40000000;
    constexpr uint32_t kItemLevelMask = 0x3FC00000;
    constexpr int kItemLevelShift = 22;

    ScatterPatch entry{};
    entry.lowCorner = low;
    entry.highCorner = high;
    char name[128];
    String_Printf(name, sizeof(name), "%s_%d", patch->placementTextureName, world->scatterVariant);
    const AssetId places = AssetId_FromName(name, 0);
    const AssetKey key(places);
    if (places && FileManager_Contains(&key, kAssetDatabaseAny))
    {
        entry.coverageAsset = Asset_Get(&places, 0);
        TextureResource_D3DTexture(static_cast<const TextureAsset*>(entry.coverageAsset), &entry.coverageTexture);
    }
    else
    {
        Banjobg_GetClass_callback_helper_82BC6538(&entry.coverageTexture);
    }
    if (patch->heightTexture)
    {
        entry.heightAsset = Asset_Get(&patch->heightTexture, 0);
        TextureResource_D3DTexture(static_cast<const TextureAsset*>(entry.heightAsset), &entry.heightTexture);
    }
    else
    {
        Banjobg_GetClass_callback_helper_82BC6538(&entry.heightTexture);
    }

    const float cell = patch->itemSpacing;
    const Vec4 size = actor_state::Minus(high, low);
    entry.itemSpacing = cell;
    const int32_t rows = Above(1.0f / cell * size.z);
    const int32_t columns = Above(1.0f / cell * size.x);
    entry.itemCount = std::min(rows * columns, kMostItems);
    entry.items = static_cast<ScatterItem*>(
        Mem_AllocZeroed(static_cast<uint32_t>(sizeof(ScatterItem) * entry.itemCount)));

    // The textures lie over the whole patch.
    const Vec4 patchLow = actor_state::Add(Vec4{patch->low[0], patch->low[1], patch->low[2], 0.0f}, offset);
    const Vec4 patchHigh = actor_state::Add(Vec4{patch->high[0], patch->high[1], patch->high[2], 0.0f}, offset);
    const Vec4 patchSize = actor_state::Minus(patchHigh, patchLow);
    const float perZ = 1.0f / patchSize.z;
    const float perX = 1.0f / patchSize.x;
    entry.uvOffset[0] = -(perX * patchLow.x);
    entry.uvOffset[1] = -(perZ * patchLow.z);
    entry.uvScale[0] = perX;
    entry.uvScale[1] = perZ;
    entry.heightScale = patchSize.y;

    // The Xbox locks both textures here (0x8263E420) and unlocks them after the loop.
    entry.coverageBlocks = D3DTexture_LevelData(entry.coverageTexture, 0, 0);
    const uint8_t* const heights = D3DTexture_LevelData(entry.heightTexture, 0, 0);
    assets::AssetData_Keep(entry.coverageBlocks);
    assets::AssetData_Keep(heights);

    const float jitter = patch->jitter;
    int32_t made = 0;
    for (int32_t row = 0; row < rows && made < entry.itemCount; ++row)
    {
        LoadingScreen_KeepAlive();
        for (int32_t column = 0; column < columns && made < entry.itemCount; ++column)
        {
            const float x = static_cast<float>(column) * cell + low.x - patchLow.x;
            const float z = static_cast<float>(row) * cell + low.z - patchLow.z;
            const float uvLow[2] = {x * perX, z * perZ};
            const float uvHigh[2] = {(x + cell) * perX, (z + cell) * perZ};
            if (entry.coverageAsset && !Texture_UvRectHasNonZeroAlpha(uvLow, uvHigh,
                                                              static_cast<const TextureAsset*>(entry.coverageAsset),
                                                              entry.coverageBlocks))
            {
                --entry.itemCount;
                continue;
            }

            const float yaw = kTurns[static_cast<uint32_t>(Random() * 4.0f)];
            const float alongZ = (jitter + jitter) * Random() + static_cast<float>(row) - jitter + 0.5f;
            const float alongX = (jitter + jitter) * Random() + static_cast<float>(column) - jitter + 0.5f;
            const float scale = (patch->maxHeightScale - patch->minHeightScale) * Random() + patch->minHeightScale;
            ScatterItem& item = entry.items[made];
            item.transform = Matrix44_RotationQuaternion(Vec4{0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f)});
            item.transform.r[1] = actor_state::Times(item.transform.r[1], scale);
            item.transform.r[3] = Vec4{alongX * cell + low.x, low.y, alongZ * cell + low.z, 1.0f};

            float least = 0.0f;
            float most = 0.0f;
            Texture_UvRectMinMaxL8(uvLow, uvHigh, static_cast<const TextureAsset*>(entry.heightAsset),
                                   heights, &least, &most);
            const Vec4 half{cell * 0.5f, 0.0f, cell * 0.5f, 0.0f};
            item.lowCorner = actor_state::Minus(item.transform.r[3], half);
            item.highCorner = actor_state::Add(item.transform.r[3], half);
            item.lowCorner.y = least * entry.heightScale + low.y;
            item.highCorner.y = most * entry.heightScale + low.y + cell;
            ++made;
        }
    }
    if (entry.itemCount <= 0)
    {
        Banjobg_util_8238DA10(&entry);
        return 0;
    }

    entry.unkA8 = 1.0f / patch->unk30;
    entry.unkA0 = patch->unk28 * 0.2f;
    entry.unkA4 = patch->animationSpeed * 0.15000001f;
    entry.model = ModelInstance_Create(&patch->itemModel, 0, nullptr, nullptr);
    entry.entity = entity;
    entry.isFirstOfPatch = static_cast<uint32_t>(first);
    entry.center = actor_state::Times(actor_state::Add(high, low), 0.5f);
    entry.radius = std::sqrt(actor_state::Dot(size, size)) * 0.5f;
    for (ScatterPatchView& view : entry.views)
        view.levelCounts[0] = entry.itemCount;
    entry.levelCount =
        static_cast<int32_t>(Banjobg_util_82BC3F38(entry.model->renderGraph->graph, entry.levelDistances, kMostLevels));
    for (int32_t i = 0; i < entry.itemCount; ++i)
    {
        uint32_t& flags = entry.items[i].flags;
        flags &= ~(kItemLimited | kItemLevelMask);
        if (Random() > kLimited)
            flags |= kItemLimited;
        const float level = (static_cast<float>(entry.levelCount - 1) - 1.0f) * Random() + 1.0f;
        flags |= static_cast<uint32_t>(static_cast<int32_t>(level)) << kItemLevelShift & kItemLevelMask;
    }
    *static_cast<ScatterPatch*>(InlineArray_Push(&world->scatterPatches)) = entry;
    return 1;
}

// 0x8238D2C0
bool Texture_UvRectHasNonZeroAlpha(const float* low, const float* high, const TextureAsset* texture,
                                   const uint8_t* blocks)
{
    constexpr uint32_t kFormatDxt5 = 0x1A200154;
    const TexelRange range = Texels(low, high, texture);
    for (int32_t y = range.y0; y < range.y1; ++y)
    {
        for (int32_t x = range.x0; x < range.x1; ++x)
        {
            if (range.format == kFormatDxt5 && Texture_SampleDxt5Alpha(blocks, range.width, x, y))
                return true;
        }
    }
    return false;
}

// 0x8238D458
void Texture_UvRectMinMaxL8(const float* low, const float* high, const TextureAsset* texture, const uint8_t* texels,
                            float* min, float* max)
{
    constexpr uint32_t kFormatL8 = 0x4900102;
    *min = 255.0f;
    *max = 0.0f;
    const TexelRange range = Texels(low, high, texture);
    for (int32_t y = range.y0; y < range.y1; ++y)
    {
        for (int32_t x = range.x0; x < range.x1; ++x)
        {
            uint8_t texel = 0;
            if (range.format == kFormatL8)
                texel = texels[y * range.width + x]; // tiled on the Xbox (0x822DC370)
            const float value = static_cast<float>(texel) * 0.0039215689f;
            *min = std::min(*min, value);
            *max = std::max(*max, value);
        }
    }
}

// 0x82515408
void SeatLocators_RegisterForNode(TownsfolkSpots* spots, ModelInstance* model,
                                  ModelInstanceAttachment* attachment)
{
    constexpr uint32_t kKindSeat = 2;
    constexpr uint32_t kSpotTypes = 0x200;
    constexpr float kSize = 6.0f;
    constexpr const char* kLocator = "SEATLOCATOR";
    for (Effect* locator = LocatorList_FindByName(&model->effects, kLocator); locator;
         locator = LocatorList_FindNextByName(&model->effects, kLocator, locator))
    {
        auto* const spot = static_cast<LevelTownsfolkSpot*>(
            Mem_Alloc(sizeof(LevelTownsfolkSpot)));
        *spot = LevelTownsfolkSpot{};
        spot->kind = kKindSeat;
        spot->width = kSize;
        spot->depth = kSize;
        spot->unk68 = 1;
        spot->capacity = 1;
        spot->isMade = 1;
        spot->locator = locator;
        // An attachment starts with its model and its frames, as the entry's follow does.
        spot->follow = reinterpret_cast<TownsfolkSpotFollow*>(attachment);
        avatar_util_82395EC8(&spot->gridEntry, spot);
        spot->gridEntry.typeBits |= kSpotTypes;
        WorldHook4_util_821EC0A0(spots, spot);
        *static_cast<LevelTownsfolkSpot**>(InlineArray_Push(&spots->madeSpots)) = spot;
    }
}

// 0x82515510
void SeatLocators_RegisterRecursive(TownsfolkSpots* spots, ModelInstance* model)
{
    for (int32_t i = 0; i < model->attachmentCount; ++i)
    {
        ModelInstanceAttachment* const attachment = &model->attachments[i];
        SeatLocators_RegisterForNode(spots, attachment->instance, attachment);
        SeatLocators_RegisterRecursive(spots, attachment->instance);
    }
}

D3DTexture* g_magentaTexture = nullptr; // 0x82DC6354
D3DTexture* g_blackTexture = nullptr;   // 0x82DC6358
D3DTexture* g_whiteTexture = nullptr;   // 0x82DC635C

// 0x82BC6548
void XOnlineStartup_helper_82BC6548()
{
    constexpr uint32_t kSize = 4;
    constexpr uint32_t kFormat = 0x18280186;
    constexpr uint32_t kTexelSize = 4;
    constexpr uint32_t kMagenta = 0xFFFF00FF;
    if (g_magentaTexture)
        return;
    const auto create = [] { return D3DDevice_CreateTexture(kSize, kSize, 1, 1, 0, kFormat, 1, 3); };
    const auto fill = [](D3DTexture* texture, uint32_t colour) {
        uint32_t texels[kSize * kSize];
        std::fill(std::begin(texels), std::end(texels), colour);
        D3DLockedRect locked{};
        D3DTexture_LockRect(texture, 0, &locked, nullptr, 0);
        const D3DRect rect{0, 0, kSize, kSize};
        TextureResource_util_827E51C8(locked.bits, static_cast<uint32_t>(locked.pitch) / kTexelSize, kSize, nullptr,
                                      texels, kSize * kTexelSize, &rect, kTexelSize);
        Common_util_8263E888(texture, 0);
    };
    g_magentaTexture = create();
    fill(g_magentaTexture, kMagenta);
    g_blackTexture = create();
    fill(g_blackTexture, 0);
    g_whiteTexture = create();
    D3DLockedRect locked{};
    D3DTexture_LockRect(g_whiteTexture, 0, &locked, nullptr, 0);
    std::memset(locked.bits, 0xFF, static_cast<size_t>(locked.pitch) * kSize);
    Common_util_8263E888(g_whiteTexture, 0);
}

// 0x82BC6538. The Xbox has XOnlineStartup make them, which the port doesn't have, so they're made here.
void Banjobg_GetClass_callback_helper_82BC6538(D3DTexture** texture)
{
    XOnlineStartup_helper_82BC6548();
    *texture = g_whiteTexture;
}
