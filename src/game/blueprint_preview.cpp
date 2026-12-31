#include "game/blueprint_preview.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <vector>

#include "core/asset_key.h"
#include "core/caff.h"
#include "core/memory.h"
#include "core/vector_constants.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/asset_handlers.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/engine.h"
#include "game/entity_math.h"
#include "game/global_shaders.h"
#include "game/ingame_view.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/objects.h"
#include "game/post_process.h"
#include "game/profiles.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_spawn.h"
#include "libraries/d3d.h"

namespace
{
constexpr int32_t kPreviewBucket = 33;
constexpr uint32_t kPreviewSize = 512;
constexpr uint8_t kAnyDatabase = 0xFF;
constexpr AssetId kLastSlotBlueprint = 1000; // ids up to it are the player's own blueprint slots
constexpr int kModelBoundsSlot = 5;          // chunk 5: its centre at 0x04, its radius at 0x10
constexpr int kModelPartsSlot = 6;           // chunk 6
constexpr int32_t kBoundsSection = 1;
constexpr int32_t kItemsSection = 2;
constexpr uint32_t kItemWords = 10;
constexpr int32_t kGridSide = 20;
constexpr uint32_t kGridCells = kGridSide * kGridSide * kGridSide;
constexpr uint32_t kNoColour = 0xFFFFFFFF;

// Block params, by their Xbox offsets.
constexpr uint32_t kOffsetSetup = 0x98;  // the kBlockModelSetups entry
constexpr uint32_t kOffsetModel = 0x124; // the model's id
constexpr uint32_t kOffsetCells = 0x12C; // the id of the asset with the cells and parts
constexpr uint32_t kOffsetParts = 0x3D8; // eight values for parts 0 to 7
constexpr uint32_t kOffsetHasSwitch = 0x3DC;
constexpr uint32_t kOffsetDrop = 0x400;  // a float

constexpr uint32_t kColourFormat = 0x18280186;
constexpr uint32_t kDepthFormat = 0x1A220197;
constexpr uint32_t kTriangleList = 4;
constexpr uint32_t kQuadStrip = 6;
constexpr uint64_t kColourWriteDirty = 1ull << 37;
constexpr uint64_t kVertexConstants0To3 = 1ull << 63;
constexpr uint64_t kPixelConstants0To3 = 1ull << 63;
constexpr uint64_t kPixelConstants4To7 = 1ull << 62;

const AssetId* ParamAsset(const ObjCreateParams* params, uint32_t offset)
{
    return reinterpret_cast<const AssetId*>(reinterpret_cast<const uint8_t*>(params) + offset);
}

uint32_t ParamWord(const ObjCreateParams* params, uint32_t offset)
{
    uint32_t value;
    std::memcpy(&value, reinterpret_cast<const uint8_t*>(params) + offset, sizeof(value));
    return value;
}

float ParamFloat(const ObjCreateParams* params, uint32_t offset)
{
    float value;
    std::memcpy(&value, reinterpret_cast<const uint8_t*>(params) + offset, sizeof(value));
    return value;
}

const ModelChunks* Chunks(const ModelInstance* instance)
{
    return reinterpret_cast<const ModelChunks*>(Caff_Pointer(instance->asset->parts));
}

Vec4 Cross3(const Vec4& a, const Vec4& b)
{
    return Vec4{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, 0.0f};
}

Vec4 Scale(const Vec4& v, float s)
{
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

// The point through the matrix, its w taken as 1.
Vec4 TransformPoint(const Vec4& p, const Matrix44& m)
{
    return Vec4{p.x * m.r[0].x + (p.y * m.r[1].x + (p.z * m.r[2].x + m.r[3].x)),
                p.x * m.r[0].y + (p.y * m.r[1].y + (p.z * m.r[2].y + m.r[3].y)),
                p.x * m.r[0].z + (p.y * m.r[1].z + (p.z * m.r[2].z + m.r[3].z)),
                p.x * m.r[0].w + (p.y * m.r[1].w + (p.z * m.r[2].w + m.r[3].w))};
}

Matrix44 TranslationMatrix(float x, float y, float z)
{
    return Matrix44{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {x, y, z, 1.0f}}};
}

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

void SetCullMode(D3DDevice* device, uint32_t value)
{
    device->rasterMode = (device->rasterMode & ~7u) | (value & 7);
    device->dirtyStates |= 0x40;
}

void DisableDepthTest(D3DDevice* device)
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

// The Xbox writes one byte of stencilMasks, counted from the high end, then dirties it.
void SetStencilByte(D3DDevice* device, uint32_t index, uint8_t value)
{
    const uint32_t shift = (3 - index) * 8;
    device->stencilMasks = (device->stencilMasks & ~(0xFFu << shift)) | (static_cast<uint32_t>(value) << shift);
    device->dirtyStates |= 0x10000000;
}

void PutConstant(float* out, const Vec4Constant& v)
{
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
    out[3] = v.w;
}

// What a block's setup entry does to its model, by the params' word at 0x98.
using BlockModelSetup = void (*)(const ObjCreateParams* params, ModelInstance* instance, int32_t unk, float* radius,
                                 Vec4* centre);

// 0x8261B920. Parts 0 to 7 from the params; with parts 2 to 7 all clear the bounds shrink to 0.75 about the origin.
void BlockModel_SetUpSeat(const ObjCreateParams* params, ModelInstance* instance, int32_t, float* radius,
                           Vec4* centre)
{
    for (uint32_t part = 0; part < 8; ++part)
        ModelObjectValues_Set(&instance->objectValues, static_cast<uint8_t>(part),
                             static_cast<uint8_t>(ParamWord(params, kOffsetParts + part * 4)));
    for (uint32_t part = 2; part < 8; ++part)
    {
        if (ParamWord(params, kOffsetParts + part * 4))
            return;
    }
    *centre = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    *radius = 0.75f;
}

// 0x82629C20. Sets the bone's matrix to its rest frame moved by the offset.
void BlockModel_OffsetBone(ModelInstance* instance, EntityBones* bones, uint32_t index, Vec4 offset)
{
    const SkeletonBone* const bone = ModelInstance_GetSkeletonBone(reinterpret_cast<void**>(instance), index);
    Matrix44 frame = g_identityMatrix;
    if (bone)
    {
        Matrix44 parent = g_identityMatrix;
        if (bone->parent != 0xFFFF)
            EntityBones_GetMatrix(&parent, bones, bone->parent);
        frame = Matrix44_Multiply(TranslationMatrix(bone->position[0], bone->position[1], bone->position[2]), parent);
    }
    Matrix44 m = Matrix44_Multiply(TranslationMatrix(offset.x, offset.y, offset.z), frame);
    if (bone)
        m = Matrix44_Multiply(TranslationMatrix(-bone->position[0], -bone->position[1], -bone->position[2]), m);
    EntityBones_SetMatrix(bones, static_cast<int32_t>(index), m);
}

// 0x826298C8. Hides parts 7 to 10, lowers the bone chunk 6 names at 0x41 by the drop and settles the one at 0x42,
// then copies slot 0's bones to the other three.
void BlockModel_SetUpWheel(const ObjCreateParams* params, ModelInstance* instance, int32_t, float*, Vec4*)
{
    for (uint8_t part = 7; part <= 10; ++part)
        ModelObjectValues_Set(&instance->objectValues, part, 0);
    const auto* const parts = static_cast<const uint8_t*>(Chunks(instance)->chunks[kModelPartsSlot]);
    const uint8_t first = parts ? parts[0x41] : 0xFF;
    const uint8_t second = parts ? parts[0x42] : 0xFF;
    const float drop = ParamFloat(params, kOffsetDrop) * 0.75f;
    auto* const bones = static_cast<EntityBones*>(instance->boneSlots[0]);
    BlockModel_OffsetBone(instance, bones, first, Vec4{0.0f, -drop, 0.0f, 0.0f});
    BlockModel_OffsetBone(instance, bones, second, Vec4{0.0f, 0.0f, 0.0f, 0.0f});
    for (int slot = 1; slot < 4; ++slot)
    {
        auto* const to = static_cast<EntityBones*>(instance->boneSlots[slot]);
        // The Xbox copies to or from null when a slot has no bones.
        void* const dest = to->hasNoBones ? nullptr : to->matrices;
        const void* const source = bones->hasNoBones ? nullptr : bones->matrices;
        if (dest && source)
            std::memcpy(dest, source, static_cast<size_t>(to->boneCount) * sizeof(Matrix44));
    }
}

// 0x8222DA48
void BlockModel_SetUpJetEngine(const ObjCreateParams* params, ModelInstance* instance, int32_t, float*, Vec4*)
{
    if (ParamWord(params, kOffsetHasSwitch))
        ModelObjectValues_Set(&instance->objectValues, 1, 1);
}

// 0x826217A8
void BlockModel_SetUpStickyBallSpringOrWeight(const ObjCreateParams*, ModelInstance* instance, int32_t, float*, Vec4*)
{
    ModelObjectValues_Set(&instance->objectValues, 1, 1);
}

// 0x8260DEC8
void BlockModel_SetUpLiquidSquirterOrAmmo(const ObjCreateParams*, ModelInstance* instance, int32_t, float*, Vec4*)
{
    ModelObjectValues_Set(&instance->objectValues, 10, 1);
}

// 0x82624F30
void BlockModel_SetUpVacomatic(const ObjCreateParams*, ModelInstance* instance, int32_t, float*, Vec4*)
{
    ModelObjectValues_Set(&instance->objectValues, 1, 0);
}

// 0x8261EC70
void BlockModel_SetUpSpotlight(const ObjCreateParams*, ModelInstance* instance, int32_t, float*, Vec4*)
{
    ModelObjectValues_Set(&instance->objectValues, 0, 0);
}

// 0x8261E858
void BlockModel_SetUpSpoiler(const ObjCreateParams*, ModelInstance* instance, int32_t, float*, Vec4*)
{
    ModelObjectValues_Set(&instance->objectValues, 2, 0);
}

// 0x821000C0: per block setup kind.
constexpr BlockModelSetup kBlockModelSetups[] = {
    nullptr, nullptr, nullptr, BlockModel_SetUpSeat, BlockModel_SetUpWheel, nullptr, nullptr, nullptr,
    BlockModel_SetUpJetEngine, nullptr, BlockModel_SetUpStickyBallSpringOrWeight, nullptr, nullptr, nullptr, BlockModel_SetUpLiquidSquirterOrAmmo, nullptr,
    nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
    BlockModel_SetUpVacomatic, nullptr, BlockModel_SetUpStickyBallSpringOrWeight, nullptr, nullptr, nullptr, nullptr, nullptr,
    BlockModel_SetUpStickyBallSpringOrWeight, nullptr, BlockModel_SetUpSpotlight, nullptr, nullptr, nullptr, BlockModel_SetUpSpoiler, nullptr,
    nullptr, nullptr, nullptr, nullptr, BlockModel_SetUpLiquidSquirterOrAmmo, nullptr,
};

// A pending part to hide: the block, the neighbour cell, the face it would join through and the part.
struct Connection
{
    int32_t block; // 0x00
    uint32_t cell; // 0x04
    int32_t face;  // 0x08
    int32_t part;  // 0x0C
};

// The face a whole-number direction points through: up, forward, down, back, left, right, else 6.
int32_t FaceOf(uint32_t direction)
{
    const int32_t x = PackedGridPos_X(direction);
    const int32_t y = PackedGridPos_Y(direction);
    const int32_t z = PackedGridPos_Z(direction);
    if (y == 1)
        return 0;
    if (z == 1)
        return 1;
    if (y == -1)
        return 2;
    if (z == -1)
        return 3;
    if (x == -1)
        return 4;
    return x == 1 ? 5 : 6;
}

uint32_t GridIndex(uint32_t cell)
{
    return static_cast<uint32_t>(
        (PackedGridPos_Z(cell) * kGridSide + PackedGridPos_Y(cell)) * kGridSide + PackedGridPos_X(cell));
}

void* GetNamedAsset(const char* name)
{
    AssetId id = 0;
    NamedAssets_Find(name, &id);
    return Asset_Get(&id, 0);
}
} // namespace

// 0x82497320 after the base's
BlueprintPreview::BlueprintPreview(GameWorld* world, const AssetId* blueprint, Profile* player)
    : LinkedWorldObject(world, kPreviewBucket)
{
    this->player = player;
    blocks = nullptr;
    upTime = 0.0f;
    textureSize = kPreviewSize;
    blockCount = 0;
    buildFailed = 0;
    isRetired = 0;
    challengeStartDisplay = nullptr;
    loadVehicleDisplay = nullptr;
    this->blueprint = *blueprint;
    paperTexture = GetNamedAsset("blueprintPaperTexture");
    pencilTexture = GetNamedAsset("blueprintPencilTexture");
    colourMapTexture = GetNamedAsset("blueprintColourMapTexture");
    flags |= 3;
    std::memset(paramsAssets, 0, sizeof(paramsAssets));
    std::memset(modelAssets, 0, sizeof(modelAssets));
    std::memset(cellsAssets, 0, sizeof(cellsAssets));
    buildFailed = BlueprintPreview_BuildBlocks(this) == 0;
}

// 0x82497438. Hands its textures to the world to release, and stops any display drawing it.
BlueprintPreview::~BlueprintPreview()
{
    WorldObjectHolder* const objects = world->objectHolder;
    if (paperTexture)
        WorldObjectHolder_HoldAsset(objects, paperTexture);
    if (pencilTexture)
        WorldObjectHolder_HoldAsset(objects, pencilTexture);
    if (colourMapTexture)
        WorldObjectHolder_HoldAsset(objects, colourMapTexture);
    if (challengeStartDisplay && challengeStartDisplay->preview == this)
    {
        challengeStartDisplay->preview = nullptr;
        if (XuiClassDynamicTexture* const texture = XuiClass_DynamicTexture_c_FromHandle(challengeStartDisplay->previewTexture))
        {
            texture->draw = nullptr;
            texture->drawData = nullptr;
            XuiClassDynamicTexture_Clear(texture);
        }
    }
    if (loadVehicleDisplay && loadVehicleDisplay->preview == this)
    {
        loadVehicleDisplay->preview = nullptr;
        if (XuiClassDynamicTexture* const texture = XuiClass_DynamicTexture_c_FromHandle(loadVehicleDisplay->previewTexture))
        {
            texture->draw = nullptr;
            texture->drawData = nullptr;
            XuiClassDynamicTexture_Clear(texture);
        }
    }
    if (blocks)
    {
        for (int32_t i = 0; i < blockCount; ++i)
            DelayedRelease_Free(blocks[i].model);
        Mem_Free(blocks);
        blocks = nullptr;
    }
}

// 0x82497570
int32_t BlueprintPreview::Update(float frameTime, int32_t)
{
    upTime += frameTime;
    return isRetired;
}

// 0x82367448
void VehicleBlockFace_GetDirection(int32_t face, Vec4* out)
{
    switch (face)
    {
    case 0:
        *out = Vec4{0.0f, 1.0f, 0.0f, 0.0f};
        break;
    case 1:
        *out = Vec4{0.0f, 0.0f, 1.0f, 0.0f};
        break;
    case 2:
        *out = Vec4{0.0f, -1.0f, 0.0f, 0.0f};
        break;
    case 3:
        *out = Vec4{0.0f, 0.0f, -1.0f, 0.0f};
        break;
    case 4:
        *out = Vec4{-1.0f, 0.0f, 0.0f, 0.0f};
        break;
    case 5:
        *out = Vec4{1.0f, 0.0f, 0.0f, 0.0f};
        break;
    default:
        *out = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        break;
    }
}

// 0x82367510
int32_t VehicleBlockFace_GetOpposite(int32_t face)
{
    switch (face)
    {
    case 0:
        return 2;
    case 1:
        return 3;
    case 2:
        return 0;
    case 3:
        return 1;
    case 4:
        return 5;
    case 5:
        return 4;
    default:
        return 6;
    }
}

// 0x8254FBA0
ModelInstance* vehicleBlock_CreateDisplayModel(const ObjCreateParams* params, int32_t unk, Vec4* centre, float* radius,
                                       uint8_t freeWhenUnused)
{
    ModelInstance* const instance =
        ModelInstance_Create(ParamAsset(params, kOffsetModel), freeWhenUnused, nullptr, nullptr);
    if (!instance)
        return nullptr;
    if (void* const cells = Asset_Get(ParamAsset(params, kOffsetCells), 1))
    {
        if (const uint32_t* const items = CellsAsset_GetSection(static_cast<const uint32_t*>(cells), kItemsSection))
        {
            const auto count = static_cast<int32_t>(items[0]);
            for (int32_t i = 0; i < count; ++i)
            {
                const uint32_t* const item = items + 2 + i * kItemWords;
                if (item[7] && static_cast<int32_t>(item[8]) != -1)
                    ModelObjectValues_Set(&instance->objectValues, static_cast<uint8_t>(item[8]), 1);
            }
        }
        Asset_Release(cells);
    }
    const auto* const bounds = static_cast<const float*>(Chunks(instance)->chunks[kModelBoundsSlot]);
    *centre = Vec4{bounds[1], bounds[2], bounds[3], 0.0f};
    *radius = bounds[4];
    // The Xbox doesn't bound the index; past the table it reads whatever follows.
    const uint32_t setup = ParamWord(params, kOffsetSetup);
    if (setup < std::size(kBlockModelSetups) && kBlockModelSetups[setup])
        kBlockModelSetups[setup](params, instance, unk, radius, centre);
    return instance;
}

// 0x824984D0. Each placed block gets its model, turned and in its cell; parts facing a filled neighbour are hidden.
int32_t BlueprintPreview_BuildBlocks(BlueprintPreview* preview)
{
    if (preview->blocks)
    {
        for (int32_t i = 0; i < preview->blockCount; ++i)
            DelayedRelease_Free(preview->blocks[i].model);
        Mem_Free(preview->blocks);
        preview->blocks = nullptr;
    }
    if (!preview->blueprint)
        return 0;
    AssetKey key(preview->blueprint);
    if (!FileManager_Contains(&key, kAnyDatabase))
        return 0;
    void* const data = preview->blueprint <= kLastSlotBlueprint
                           ? Storage_LoadAssetSync(&preview->blueprint, preview->player, 0, 0, 0)
                           : Asset_Get(&preview->blueprint, 0);
    if (!data)
        return 0;
    const auto* const blueprint = static_cast<const VehicleBlueprint*>(data);
    preview->blockCount = blueprint->blockCount;
    if (!preview->blockCount)
    {
        Asset_Release(data);
        return 0;
    }

    uint8_t grid[kGridCells] = {};
    std::vector<Connection> connections;
    connections.reserve(20);
    preview->blocks = static_cast<BlueprintPreview::Block*>(Mem_Alloc(static_cast<uint32_t>(preview->blockCount) << 6));
    const int32_t listed = preview->blockCount;
    int32_t placed = 0;
    const VehicleBlueprintBlock* record = blueprint->blocks;
    if (listed > 0)
    {
        do
        {
            ObjCreateParams* const params = Asset_AllocCopy(&record->asset);
            if (params && *ParamAsset(params, kOffsetModel) && !record->looseId)
            {
                void* const asset = Asset_Get(&record->asset, 1);
                preview->paramsAssets[placed] = asset;
                const auto* const own = static_cast<const ObjCreateParams*>(asset);
                if (*ParamAsset(own, kOffsetModel))
                    preview->modelAssets[placed] = Asset_Get(ParamAsset(own, kOffsetModel), 1);
                if (*ParamAsset(own, kOffsetCells))
                    preview->cellsAssets[placed] = Asset_Get(ParamAsset(own, kOffsetCells), 1);

                BlueprintPreview::Block& block = preview->blocks[placed];
                block.asset = record->asset;
                Vec4 centre;
                float radius;
                block.model = vehicleBlock_CreateDisplayModel(params, 0, &centre, &radius, 1);
                const auto x = static_cast<int8_t>(record->cell[0]);
                const auto y = static_cast<int8_t>(record->cell[1]);
                const auto z = static_cast<int8_t>(record->cell[2]);
                block.cell = Vec4{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z), 0.0f};
                block.angles[0] = record->angles[0];
                block.angles[1] = record->angles[1];
                block.angles[2] = record->angles[2];
                block.colour = record->hasColour ? record->colour : kNoColour;
                block.isHighlighted = 0;
                // Without a cells asset the Xbox leaves the corners as the allocation had them.
                if (*ParamAsset(params, kOffsetCells))
                {
                    void* const cells = Asset_Get(ParamAsset(params, kOffsetCells), 1);
                    const auto* const bounds = reinterpret_cast<const int32_t*>(
                        CellsAsset_GetSection(static_cast<const uint32_t*>(cells), kBoundsSection));
                    block.lowCorner = PackedGridPos_Make(bounds[1], bounds[2], bounds[3]);
                    block.highCorner = PackedGridPos_Make(bounds[4], bounds[5], bounds[6]);
                    Asset_Release(cells);
                }
                const uint32_t position = PackedGridPos_Make(x, y, z);
                block.lowCorner = PackedGridPos_Add(block.lowCorner, position);
                block.highCorner = PackedGridPos_Add(block.highCorner, position);
                RenderGraphInstance_SetTint(block.model->renderGraph, 0, kVecOne.x, kVecOne.y, kVecOne.z);

                // Each flagged part marks its face of its cell, and waits on the neighbour across it.
                void* const cells = Asset_Get(ParamAsset(params, kOffsetCells), 1);
                const Vec4 turn = Quat_Normalize(Quat_FromEuler(record->angles));
                const uint32_t* const items =
                    CellsAsset_GetSection(static_cast<const uint32_t*>(cells), kItemsSection);
                const int32_t count = items ? static_cast<int32_t>(items[0]) : 0;
                for (int32_t i = 0; i < count; ++i)
                {
                    const uint32_t* const item = items + 2 + i * kItemWords;
                    if (!item[7])
                        continue;
                    uint32_t cell = PackedGridPos_Make(static_cast<int32_t>(item[0]), static_cast<int32_t>(item[1]),
                                                       static_cast<int32_t>(item[2]));
                    PackedGridPos_Rotate(&cell, &turn, &cell);
                    cell = PackedGridPos_Add(cell, position);
                    const uint32_t index = GridIndex(cell);
                    if (index >= kGridCells)
                        continue;
                    Vec4 face;
                    VehicleBlockFace_GetDirection(static_cast<int32_t>(item[3]), &face);
                    const Vec4 turned = Quat_Rotate(turn, face);
                    const uint32_t direction = PackedGridPos_Make(
                        Math_RoundToInt(turned.x), Math_RoundToInt(turned.y), Math_RoundToInt(turned.z));
                    const int32_t side = FaceOf(direction);
                    grid[index] |= static_cast<uint8_t>(1 << side);
                    const uint32_t neighbour = PackedGridPos_Add(direction, cell);
                    const auto part = static_cast<int32_t>(item[8]);
                    const int32_t nx = PackedGridPos_X(neighbour);
                    const auto ny = static_cast<uint32_t>(PackedGridPos_Y(neighbour));
                    const auto nz = static_cast<uint32_t>(PackedGridPos_Z(neighbour));
                    if (part > -1 && nx >= 0 && nx < kGridSide - 1 && ny <= kGridSide - 2 && nz <= kGridSide - 2)
                        connections.push_back(Connection{placed, (nz * kGridSide + ny) * kGridSide + nx,
                                                         VehicleBlockFace_GetOpposite(side), part});
                }
                Asset_Release(cells);
                ++placed;
            }
            else
            {
                --preview->blockCount;
            }
            ++record;
            if (params)
                Mem_Free(params);
        } while (placed < preview->blockCount);
    }

    for (int32_t i = 0; i < listed; ++i)
    {
        if (preview->paramsAssets[i])
        {
            Asset_Release(preview->paramsAssets[i]);
            preview->paramsAssets[i] = nullptr;
        }
        if (preview->cellsAssets[i])
        {
            Asset_Release(preview->cellsAssets[i]);
            preview->cellsAssets[i] = nullptr;
        }
        if (preview->modelAssets[i])
        {
            Asset_Release(preview->modelAssets[i]);
            preview->modelAssets[i] = nullptr;
        }
    }
    for (const Connection& connection : connections)
    {
        if (grid[connection.cell] & (1 << connection.face))
            ModelObjectValues_Set(&preview->blocks[connection.block].model->objectValues,
                                 static_cast<uint8_t>(connection.part), 0);
    }
    for (int32_t i = 0; i < preview->blockCount; ++i)
        ModelObjectState_UpdateShownObjects(&preview->blocks[i].model->objectState, 0);
    Asset_Release(data);
    return 1;
}

// 0x82498210. The Xbox reads the first block even with none, and leaves the centre's w as the stack had it.
float BlueprintPreview_GetBoundingSphere(const BlueprintPreview* preview, Vec4* centre)
{
    const BlueprintPreview::Block* const blocks = preview->blocks;
    int32_t low[3] = {PackedGridPos_X(blocks[0].lowCorner), PackedGridPos_Y(blocks[0].lowCorner),
                      PackedGridPos_Z(blocks[0].lowCorner)};
    int32_t high[3] = {PackedGridPos_X(blocks[0].highCorner), PackedGridPos_Y(blocks[0].highCorner),
                       PackedGridPos_Z(blocks[0].highCorner)};
    for (int32_t i = 1; i < preview->blockCount; ++i)
    {
        const uint32_t a = blocks[i].lowCorner;
        const uint32_t b = blocks[i].highCorner;
        low[0] = std::min(low[0], PackedGridPos_X(a));
        low[1] = std::min(low[1], PackedGridPos_Y(a));
        low[2] = std::min(low[2], PackedGridPos_Z(a));
        high[0] = std::max(high[0], PackedGridPos_X(b));
        high[1] = std::max(high[1], PackedGridPos_Y(b));
        high[2] = std::max(high[2], PackedGridPos_Z(b));
    }
    const Vec4 min{static_cast<float>(low[0]), static_cast<float>(low[1]), static_cast<float>(low[2]), 0.0f};
    const Vec4 max{static_cast<float>(high[0]), static_cast<float>(high[1]), static_cast<float>(high[2]), 0.0f};
    *centre = Vec4{(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f, (min.z + max.z) * 0.5f, 0.0f};
    const float dx = max.x - min.x;
    const float dy = max.y - min.y;
    const float dz = max.z - min.z;
    const float length = std::sqrt(dx * dx + dy * dy + dz * dz);
    return length * 0.5f + 1.5f;
}

// 0x82498010. Copies the source into the dest through global pixel shader 27.
void BlueprintPreview_DetectEdges(D3DDevice* device, D3DTexture* source, D3DTexture* dest)
{
    struct Vertex
    {
        float x, y, z, u, v;
    };
    D3DDevice_Clear(device, 0, nullptr, 0x3F, 0x808080, 1.0f, 0, false);
    SetDeclaration(device, g_positionTextureDecl);
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_pixelShaders[27]);
    D3DDevice_SetTexture(device, 0, source, SamplerBit(0));
    DisableDepthTest(device);
    D3DDevice_SetAlphaBlendEnable(device, 0);
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    D3DDevice_SetVertexShaderConstantF(device, 0, &g_identityMatrix.r[0].x, 4, kVertexConstants0To3);
    if (auto* const quad = static_cast<Vertex*>(D3DDevice_BeginVertices(device, kQuadStrip, 4, sizeof(Vertex))))
    {
        quad[0] = {-1.0f, 1.0f, 0.0f, 0.0f, 0.0f};
        quad[1] = {-1.0f, -1.0f, 0.0f, 0.0f, 1.0f};
        quad[2] = {1.0f, 1.0f, 0.0f, 1.0f, 0.0f};
        quad[3] = {1.0f, -1.0f, 0.0f, 1.0f, 1.0f};
        device->commandPosition = device->verticesEnd;
    }
    D3DDevice_Resolve(device, 0, nullptr, dest, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
}

// 0x824993A8. Each block's model, turned by its angles and the preview's spin, about the centre.
void BlueprintPreview_DrawBlocks(BlueprintPreview* preview, int32_t mode, const Vec4* centre, DrawContext* context)
{
    D3DDevice* const device = context->device;
    RenderFrameMessage message{};
    message.drawContext = context;
    message.drawMode = mode;
    message.boneSlot = preview->world->frameIndex;
    message.viewport = 0;
    message.color = Vec4{kVecOne.x, kVecOne.y, kVecOne.z, kVecOne.w};
    message.skipsAttachments = 0;
    message.tintPulse = 0.0f;
    message.drawFlags = 3;
    device->stencilEnabled = 1;
    device->depthStencil = (device->depthStencil & ~1u) | (device->depthStencilSurface ? 1u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil = (device->depthStencil & ~0x1C000u) | 0x8000u;
    device->dirtyStates |= 0x800;
    device->depthStencil |= 0x700;
    device->dirtyStates |= 0x800;
    SetStencilByte(device, 2, 1);
    SetStencilByte(device, 1, 1);
    SetStencilByte(device, 3, 0);
    DrawContext_PrepareForMode(nullptr, context, mode);
    for (int32_t i = 0; i < preview->blockCount; ++i)
    {
        BlueprintPreview::Block& block = preview->blocks[i];
        float s0, c0, s1, c1, s2, c2;
        Math_SinCos(block.angles[0], &s0, &c0);
        Math_SinCos(block.angles[1], &s1, &c1);
        Math_SinCos(block.angles[2], &s2, &c2);
        const Matrix44 rotation{{{s1 * s0 * s2 + c2 * c1, s2 * c0, s2 * c1 * s0 - c2 * s1, 0.0f},
                                 {s1 * s0 * c2 - s2 * c1, c2 * c0, s2 * s1 + c2 * c1 * s0, 0.0f},
                                 {s1 * c0, -s0, c1 * c0, 0.0f},
                                 {block.cell.x - centre->x, block.cell.y - centre->y,
                                  block.cell.z - centre->z, 1.0f}}};
        Matrix44 spin;
        Matrix44_SetRotationY(&spin, preview->upTime);
        const Matrix44 placement = Matrix44_Multiply(rotation, spin);
        const Matrix44 view = context->view;
        ModelObjectState_SelectLods(&block.model->objectState, 0, &view, &placement, 10.0f, 0, 0xFFFFFFFF);
        if (block.isHighlighted)
        {
            SetStencilByte(device, 3, 1);
            float colour[4];
            Color_UnpackArgb(block.colour, colour);
            RenderGraphInstance_SetTint(block.model->renderGraph, 0, colour[0], colour[1], colour[2]);
        }
        ModelInstance_Draw(block.model, &message, &placement, 1, 0, -1);
        if (block.isHighlighted)
        {
            SetStencilByte(device, 3, 0);
            RenderGraphInstance_SetTint(block.model->renderGraph, 0, kVecOne.x, kVecOne.y, kVecOne.z);
        }
    }
}

// 0x82497588. Draws the blocks from above and to the side into a colour and depth texture, then the paper with
// them pencilled on through global pixel shader 28; without blocks, the paper alone.
void BlueprintPreview_Render(BlueprintPreview* preview)
{
    struct PaperVertex
    {
        float x, y;
        float u, v;
        float u2, v2;
    };
    D3DDevice* const device = g_device;
    DrawContext* const context = g_drawContexts[2];
    for (uint32_t sampler = 0; sampler < 4; ++sampler)
    {
        SetSamplerAddressModes(device, sampler, 0, 0);
        D3DDevice_SetSamplerMagFilter(device, sampler, 1);
        D3DDevice_SetSamplerMinFilter(device, sampler, 1);
    }
    const uint32_t size = preview->textureSize;
    D3DTexture picture;
    D3DTexture copy;
    D3DTexture depth;
    uint32_t pictureSize = 0;
    uint32_t copySize = 0;
    PostProcess_LargeBufferTexture(&picture, size, size, kColourFormat, 0, &pictureSize);
    PostProcess_LargeBufferTexture(&copy, size, size, kColourFormat, pictureSize, &copySize);
    PostProcess_LargeBufferTexture(&depth, size, size, kDepthFormat, pictureSize + copySize, nullptr);
    const uint32_t savedMask = device->colourWriteMask;
    D3DViewport viewport;
    D3DDevice_GetViewport(device, &viewport);

    if (!preview->buildFailed)
    {
        const D3DSurfaceParameters colourParameters{0, 0, 0};
        const D3DSurfaceParameters depthParameters{
            EdramTiles(size, size, kColourFormat, 0), 3600 - ((((size + 31) >> 5) * ((size + 15) >> 4)) & 0x7FFFFF),
            0};
        D3DSurface* const colourSurface = D3DDevice_CreateSurface(size, size, kColourFormat, 0, &colourParameters);
        D3DSurface* const depthSurface = D3DDevice_CreateSurface(size, size, kDepthFormat, 0, &depthParameters);
        D3DSurface* const target = device->renderTarget;
        if (target)
            D3DResource_AddRef(target);
        auto* const savedDepth = static_cast<D3DSurface*>(device->depthStencilSurface);
        if (savedDepth)
            D3DResource_AddRef(savedDepth);
        D3DDevice_SetRenderTarget(device, 0, colourSurface);
        D3DDevice_SetDepthStencilSurface(device, depthSurface);
        D3DDevice_Clear(device, 0, nullptr, 0x3F, 0xFFFFFF, 1.0f, 0, false);

        // Back along a fixed direction four radii, then an off-centre projection about the bounds' corners.
        constexpr float kNear = 0.1f; // flt_820FF3BC
        Vec4 centre;
        const float radius = BlueprintPreview_GetBoundingSphere(preview, &centre);
        const Vec4 up{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
        const Vec4 direction = Vec3_Normalize(Vec4{0.4f, -0.21f, -0.89f, 0.0f}); // unk_821689A0
        const Vec4 eye = Scale(direction, radius * -4.0f);
        const Matrix44 view = Matrix44_LookTo(eye, eye, up);
        const Matrix44 savedView = context->view;
        DrawContext_SetView(context, &view);
        const Vec4 right = Vec3_Normalize(Cross3(direction, up));
        const Vec4 upward = Cross3(right, direction);
        const Vec4 reach = Add(Scale(upward, radius), Scale(right, radius));
        Vec4 a = TransformPoint(reach, view);
        Vec4 b = TransformPoint(Scale(reach, -1.0f), view);
        a = Scale(a, kNear / a.z);
        b = Scale(b, kNear / b.z);
        // The Xbox takes the x scale and offset from the y extent and the y ones from the x extent.
        const float invY = 1.0f / (b.y - a.y);
        const float invX = 1.0f / (b.x - a.x);
        const Matrix44 projection{{{0.2f * invY, 0.0f, 0.0f, 0.0f},
                                   {0.0f, 0.2f * invX, 0.0f, 0.0f},
                                   {(a.y + b.y) * invY, (a.x + b.x) * invX, -1.0001f, -1.0f},
                                   {0.0f, 0.0f, -0.10001f, 0.0f}}};
        const Matrix44 savedProjection = context->projection;
        DrawContext_SetProjection(context, &projection);
        DrawContext_SetFixedLights(context, nullptr);
        device->colourWriteMask = 15;
        device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? 15u : 0u);
        device->dirtyStates |= kColourWriteDirty;
        device->depthStencil = (device->depthStencil & ~0x70u) | 0x30u;
        device->dirtyStates |= 0x20800;
        BlueprintPreview_DrawBlocks(preview, 4, &centre, context);
        BlueprintPreview_DrawBlocks(preview, 8, &centre, context);
        DrawContext_SetView(context, &savedView);
        DrawContext_SetProjection(context, &savedProjection);

        D3DDevice_Resolve(device, 0, nullptr, &picture, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
        D3DDevice_Resolve(device, 4, nullptr, &depth, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
        BlueprintPreview_DetectEdges(device, &picture, &copy);
        D3DDevice_SetRenderTarget(device, 0, target);
        D3DDevice_SetDepthStencilSurface(device, savedDepth);
        if (target)
            D3DResource_Release(target);
        if (savedDepth)
            D3DResource_Release(savedDepth);
        D3DResource_Release(colourSurface);
        D3DResource_Release(depthSurface);
        DrawContext_SetOwnLights(context, 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                    nullptr, nullptr);
    }

    SetCullMode(device, 0);
    D3DDevice_SetAlphaBlendEnable(device, 0);
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    DisableDepthTest(device);
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    SetDeclaration(device, g_position2TextureX2Decl);
    D3DDevice_SetVertexShader(device, g_textureX2VertexShader);
    D3DTexture depthView;
    if (preview->buildFailed)
    {
        D3DDevice_SetPixelShader(device, g_textureConstantPixelShader);
        PutConstant(device->pixelConstant0, kVecOne);
        device->dirtyPixelConstants |= kPixelConstants0To3;
    }
    else
    {
        D3DDevice_SetPixelShader(device, g_pixelShaders[28]);
        D3DDevice_SetTexture(device, 1, &picture, SamplerBit(1));
        D3DDevice_SetTexture(device, 2, &copy, SamplerBit(2));
        TextureResource_BindToSampler(static_cast<const TextureAsset*>(preview->colourMapTexture), 3, device);
        // The depth, read as a colour texture over the same memory.
        D3DSurfaceDesc desc;
        D3DTexture_GetLevelDesc(&depth, 0, &desc);
        XGSetTextureHeader(desc.width, desc.height, 1, 0, kColourFormat, 0, 0, 0, desc.width * 4, &depthView, nullptr,
                           nullptr);
        XGOffsetBaseTextureAddress(&depthView, depth.baseAddressWord & ~0xFFFu, 0);
        D3DDevice_SetTexture(device, 4, &depthView, SamplerBit(4));
        PutConstant(device->pixelConstant4, kVecOne);
        device->dirtyPixelConstants |= kPixelConstants4To7;
        D3DDevice_SetSamplerMinFilter(device, 4, 0);
        D3DDevice_SetSamplerMagFilter(device, 4, 0);
    }
    device->colourWriteMask = savedMask;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? (savedMask & 0xF) : 0u);
    device->dirtyStates |= kColourWriteDirty;
    D3DDevice_SetViewport(device, &viewport);
    TextureResource_BindToSampler(static_cast<const TextureAsset*>(preview->paperTexture), 0, device);
    D3DDevice_SetVertexShaderConstantF(device, 0, &g_identityMatrix.r[0].x, 4, kVertexConstants0To3);
    if (auto* const paper =
            static_cast<PaperVertex*>(D3DDevice_BeginVertices(device, kTriangleList, 3, sizeof(PaperVertex))))
    {
        // One triangle over the whole target.
        paper[0] = {-1.005f, -1.0f, 0.0f, 1.0f, 0.0f, 1.0f};
        paper[1] = {-1.005f, 3.0f, 0.0f, -1.0f, 0.0f, -1.0f};
        paper[2] = {2.995f, -1.0f, 2.0f, 1.0f, 2.0f, 1.0f};
        device->commandPosition = device->verticesEnd;
    }
    D3DDevice_SetTexture(device, 1, nullptr, SamplerBit(1));
    D3DDevice_SetTexture(device, 2, nullptr, SamplerBit(2));
    D3DDevice_SetTexture(device, 4, nullptr, SamplerBit(4));
    device->colourWriteMask = 15;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? 15u : 0u);
    device->dirtyStates |= kColourWriteDirty;
}

// 0x82499940
void BlueprintPreview_DrawTexture(void*, void* data)
{
    BlueprintPreview_Render(static_cast<BlueprintPreview*>(data));
}
