#include "game/render_spatial.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <new>

#include "core/block_pool.h"
#include "core/caff.h"
#include "core/memory.h"
#include "core/recursive_lock.h"
#include "game/asset_handlers.h"
#include "game/draw_context.h"
#include "game/engine.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/ray_tracing.h"
#include "game/render_frame.h"
#include "game/render_passes.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "platform/platform.h"

// 0x82CF00C0, its static initializer; the overlaps are in the data.
const SpatialGridSpacing kGridSpacings[3] = { // 0x82DA2350
    {{100.0f, 100.0f, 100.0f, 0.0f}, 0.33f, {}},
    {{200.0f, 200.0f, 200.0f, 0.0f}, 0.33f, {}},
    {{1000.0f, 1000.0f, 1000.0f, 0.0f}, 0.33f, {}},
};

// 0x82CF0160, its static initializer.
const Vec4 kUnitCubeCorners[8] = {{0.0f, 0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, // 0x82E1BDA0
                              {0.0f, 0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 1.0f, 0.0f},
                              {0.0f, 1.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 0.0f}};

int32_t g_testsOcclusion = 1;                          // 0x82D990A8
int32_t g_dropsTinyItems = 1;                          // 0x82D990B0
float g_tiniestSeenSize = 0x1.4E3BCEp-8f;              // 0x82D990B4
const int32_t kPartlyInEveryFrustum[4] = {1, 1, 1, 1}; // 0x82D993C0

namespace
{
constexpr int kModelBoundsSlot = 5;     // chunk 5: its box's min at 0x28, max at 0x34
constexpr int kModelOccludersSlot = 20; // its occluder count, then their address
constexpr int kModelShadowBallsSlot = 19; // chunk 26
constexpr int kBlocksAcross = 24;
constexpr int kBlocksDown = 12;
constexpr int kPixelsAcross = 192;
constexpr int kPixelsDown = 96;

const ModelChunks* Chunks(const ModelInstance* model)
{
    return reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
}

SpatialGridCell& Cell(const SpatialGrid* grid, int32_t x, int32_t y, int32_t z)
{
    return grid->cells[(z * grid->layers + y) * grid->columns + x];
}

int32_t CellKey(int32_t grid, int32_t x, int32_t y, int32_t z)
{
    const uint32_t key = ((static_cast<uint32_t>(grid) << 8 | static_cast<uint8_t>(x)) << 8 | static_cast<uint8_t>(y))
                             << 8 |
                         static_cast<uint8_t>(z);
    return static_cast<int32_t>(key);
}

// The bounds of a range of cells, widened by the overlap.
void RangeBounds(const SpatialGrid* grid, int32_t x0, int32_t y0, int32_t z0, int32_t x1, int32_t y1, int32_t z1,
                 Vec4* min, Vec4* max)
{
    const Vec4& size = grid->cellSize;
    const Vec4& origin = grid->boundsLow;
    const float overX = size.x * grid->overlap;
    const float overY = grid->overlap * size.y;
    const float overZ = grid->overlap * size.z;
    *min = Vec4{size.x * static_cast<float>(x0) + origin.x - overX, size.y * static_cast<float>(y0) + origin.y - overY,
                size.z * static_cast<float>(z0) + origin.z - overZ, 0.0f};
    *max = Vec4{size.x * static_cast<float>(x1) + origin.x + overX, size.y * static_cast<float>(y1) + origin.y + overY,
                size.z * static_cast<float>(z1) + origin.z + overZ, 0.0f};
}

// x, y and z through the rows, z first as the Xbox adds them.
Vec4 TransformPoint(const Vec4& p, const Matrix44& m)
{
    Vec4 out;
    out.x = p.x * m.r[0].x + (p.y * m.r[1].x + (p.z * m.r[2].x + m.r[3].x));
    out.y = p.x * m.r[0].y + (p.y * m.r[1].y + (p.z * m.r[2].y + m.r[3].y));
    out.z = p.x * m.r[0].z + (p.y * m.r[1].z + (p.z * m.r[2].z + m.r[3].z));
    out.w = p.x * m.r[0].w + (p.y * m.r[1].w + (p.z * m.r[2].w + m.r[3].w));
    return out;
}

float Dot4(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

int32_t Clamp(int32_t value, int32_t high)
{
    return std::min(std::max(value, 0), high);
}

// The light's node in the skip list, or null.
RendererLight* FindLight(RendererLights* lights, int32_t handle)
{
    RendererLightNode* const head = &lights->head;
    RendererLightNode* node = head;
    for (int32_t level = lights->topLevel; level >= 0; --level)
    {
        for (RendererLightNode* next = node->nextAtLevel[level]; next != head && next->handle < handle;
             next = next->nextAtLevel[level])
            node = next;
    }
    RendererLightNode* const found = node->nextAtLevel[0];
    return found != head && found->handle == handle ? &found->light : nullptr;
}

// Takes the light out of each cell it was in; a cell left empty is erased.
void RemoveFromCells(RendererLights* lights, RendererLight* light)
{
    for (const int32_t* key = light->cells.first; key < light->cells.end; ++key)
    {
        const auto it = lights->cells.find(*key);
        if (it == lights->cells.end())
            continue;
        LightGridCell& cell = it->second;
        for (uint32_t i = 0; i < cell.lightCount; ++i)
        {
            if (cell.lights[i] == light)
            {
                cell.lights[i] = cell.lights[cell.lightCount - 1];
                --cell.lightCount;
                break;
            }
        }
        if (!cell.lightCount)
        {
            ScopedRecursiveLock lock(&lights->lock);
            lights->cells.erase(it);
        }
    }
}

// The sphere is past one of the six planes.
bool SphereOutside(const Vec4* planes, const Vec4& centre, float radius)
{
    const Vec4 point{centre.x, centre.y, centre.z, 1.0f};
    for (int i = 0; i < 6; ++i)
    {
        if (Dot4(point, planes[i]) > radius)
            return true;
    }
    return false;
}

// Seen past the depth buffer, unless too small first; only the view frustum is tested.
int32_t ViewVisible(const RenderSpatial* spatial, const WorldDrawEntry* entry, int32_t frustum,
                    const Vec4& centre, float radius)
{
    if (frustum != 2)
        return 1;
    if (!(entry->flags[0] & 0x400000) && !(entry->flags[1] & 0x400000) && g_dropsTinyItems)
    {
        const float dx = spatial->cameraPosition.x - centre.x;
        const float dy = spatial->cameraPosition.y - centre.y;
        const float dz = spatial->cameraPosition.z - centre.z;
        if (radius / (dx * dx + dy * dy + dz * dz) * radius * 100.0f < g_tiniestSeenSize)
            return 0;
    }
    if (!spatial->drawnOccluders || !g_testsOcclusion)
        return 1;
    const Vec4 min{centre.x - radius, centre.y - radius, centre.z - radius, centre.w - radius};
    const Vec4 max{centre.x + radius, centre.y + radius, centre.z + radius, centre.w + radius};
    return RenderOcclusionBuffer_IsBoxVisible(spatial->occlusionBuffer, &min, &max) != 0;
}

// Whether the item is seen in the frustum: isInFirstCascade to isInShadowTile.
int32_t& Shown(RendererDrawItem* item, int32_t frustum)
{
    int32_t* const shown[4] = {&item->isInFirstCascade, &item->isInSecondCascade, &item->isInView, &item->isInShadowTile};
    return *shown[frustum];
}

// The cell's state in each frustum, or a partial state in all for no cell.
const int32_t* CellStates(const RenderSpatial* spatial, int32_t cell)
{
    if (cell == -1)
        return kPartlyInEveryFrustum;
    const auto key = static_cast<uint32_t>(cell);
    return Cell(spatial->grids[key >> 24], static_cast<int32_t>((key >> 16) & 0xFF),
                static_cast<int32_t>((key >> 8) & 0xFF), static_cast<int32_t>(key & 0xFF))
        .frustumStates;
}

bool AnyState(const int32_t* states)
{
    return states[0] || states[1] || states[2] || states[3];
}

// A new item for the entry, seen everywhere until tested.
RendererDrawItem* PushItem(RendererDrawItems* items, int32_t viewport,
                                        WorldDrawEntry* entry)
{
    RendererDrawItem* const item = &items->items[viewport][items->itemCounts[viewport]++];
    item->entry = entry;
    item->isInFirstCascade = 1;
    item->isInSecondCascade = 1;
    item->isInView = 1;
    item->isInShadowTile = 1;
    item->sortKey = 0;
    return item;
}

void SetUnitScales(WorldDrawEntry* entry)
{
    for (float& scale : entry->color)
        scale = 1.0f;
}

// A matrix of the list's placing the point.
Matrix44* PlaceAt(WorldDrawList* list, const Vec4& position)
{
    Matrix44* const matrix = &list->matrices[list->matrixCount++];
    matrix->r[0] = Vec4{1.0f, 0.0f, 0.0f, 0.0f};
    matrix->r[1] = Vec4{0.0f, 1.0f, 0.0f, 0.0f};
    matrix->r[2] = Vec4{0.0f, 0.0f, 1.0f, 0.0f};
    matrix->r[3] = Vec4{position.x, position.y, position.z, 1.0f};
    return matrix;
}

// The box's size and centre, as FindGridCell takes them.
void BoxExtent(const Vec4& min, const Vec4& max, Vec4* extent, Vec4* centre)
{
    *extent = Vec4{max.x - min.x, max.y - min.y, max.z - min.z, max.w - min.w};
    *centre = Vec4{(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f, (min.z + max.z) * 0.5f, (min.w + max.w) * 0.5f};
}
} // namespace

// 0x82382C28
int32_t* RenderIntVector_PushBack(RenderIntVector* vector)
{
    if (vector->end == vector->capacityEnd)
    {
        const int32_t count = static_cast<int32_t>(vector->end - vector->first);
        const int32_t capacity = vector->growth + count;
        const uint32_t size = static_cast<uint32_t>(capacity) * sizeof(int32_t);
        auto* const block = static_cast<int32_t*>(vector->first ? Mem_Realloc(vector->first, size) : Mem_Alloc(size));
        vector->first = block;
        vector->end = block + count;
        vector->capacityEnd = block + capacity;
    }
    ++vector->count;
    return vector->end++;
}

// 0x82381250
RenderSpatial* RenderSpatial_Init(RenderSpatial* spatial)
{
    spatial->levelModel = nullptr;
    const Vec4 min{-1000.0f, -1000.0f, -1000.0f, 0.0f};
    const Vec4 max{1000.0f, 1000.0f, 1000.0f, 0.0f};
    for (int i = 0; i < 3; ++i)
    {
        void* const block = Mem_Alloc(sizeof(SpatialGrid));
        spatial->grids[i] = block ? SpatialGrid_Init(static_cast<SpatialGrid*>(block), &min, &max,
                                                      &kGridSpacings[i].cellSize, kGridSpacings[i].overlap)
                                   : nullptr;
    }
    spatial->occluderCount = 0;
    spatial->drawnOccluders = 0;
    auto* const buffer = static_cast<RenderOcclusionBuffer*>(Mem_Alloc(sizeof(RenderOcclusionBuffer)));
    if (buffer)
    {
        buffer->blocks =
            static_cast<RenderOcclusionBlock*>(Mem_Alloc(kBlocksAcross * kBlocksDown * sizeof(RenderOcclusionBlock)));
        buffer->view = g_identityMatrix;
        buffer->projection = g_identityMatrix;
    }
    spatial->occlusionBuffer = buffer;
    return spatial;
}

// 0x823816E0
int32_t RenderSpatial_FindGridCell(const RenderSpatial* spatial, const Vec4* extent, const Vec4* centre)
{
    int32_t index = 0;
    for (; index < 3; ++index)
    {
        if (SpatialGrid_CellContainsBox(spatial->grids[index], extent, centre))
            break;
    }
    if (index >= 3)
        return -1;
    int32_t x, y, z;
    SpatialGrid_PointToCell(spatial->grids[index], centre, &x, &y, &z);
    return CellKey(index, x, y, z);
}

// 0x82381818
void RenderSpatial_RecreateGrids(RenderSpatial* spatial, const ModelInstance* level)
{
    const auto* const box = static_cast<const float*>(Chunks(level)->chunks[kModelBoundsSlot]);
    const Vec4 min{box[10], box[11], box[12], 0.0f};
    const Vec4 max{box[13], box[14], box[15], 0.0f};
    if (!(max.x - min.x > 0.0f && max.y - min.y > 0.0f && max.z - min.z > 0.0f))
        return;
    spatial->levelLow = min;
    spatial->levelHigh = max;
    for (int i = 0; i < 3; ++i)
    {
        if (SpatialGrid* const old = spatial->grids[i])
        {
            if (old->cells)
                Mem_Free(old->cells);
            Mem_Free(old);
        }
        void* const block = Mem_Alloc(sizeof(SpatialGrid));
        spatial->grids[i] = block ? SpatialGrid_Init(static_cast<SpatialGrid*>(block), &spatial->levelLow,
                                                      &spatial->levelHigh, &kGridSpacings[i].cellSize, kGridSpacings[i].overlap)
                                   : nullptr;
    }
}

// 0x82381958. The count is taken whole; past 128 the Xbox writes on past the occluders.
void RenderSpatial_LoadOccluders(RenderSpatial* spatial, const ModelInstance* level)
{
    const auto* const chunk = static_cast<const uint32_t*>(Chunks(level)->chunks[kModelOccludersSlot]);
    if (!chunk)
        return;
    spatial->occluderCount = static_cast<int32_t>(chunk[0]);
    const auto* const sources = reinterpret_cast<const ModelOccluder*>(Caff_Pointer(chunk[1]));
    constexpr float kMax = 3.4028235e38f;
    for (int32_t i = 0; i < spatial->occluderCount; ++i)
    {
        const ModelOccluder& source = sources[i];
        RenderOccluder& occluder = spatial->occluders[i];
        Matrix44 world = Matrix44_RotationQuaternion(Quat_Normalize(Quat_FromEuler(source.angles)));
        world.r[3] = Vec4{source.position[0], source.position[1], source.position[2], 1.0f};
        for (int c = 0; c < 8; ++c)
        {
            const Vec4& corner = kUnitCubeCorners[c];
            const Vec4 local{source.size[0] * corner.x - source.size[0] * 0.5f,
                             source.size[1] * corner.y - source.size[1] * 0.5f,
                             source.size[2] * corner.z - source.size[2] * 0.5f, 0.0f};
            occluder.corners[c] = TransformPoint(local, world);
        }
        occluder.boundsLow = Vec4{kMax, kMax, kMax, 0.0f};
        occluder.boundsHigh = Vec4{-kMax, -kMax, -kMax, 0.0f};
        for (const Vec4& corner : occluder.corners)
        {
            occluder.boundsLow = Vec4{std::min(occluder.boundsLow.x, corner.x), std::min(occluder.boundsLow.y, corner.y),
                                  std::min(occluder.boundsLow.z, corner.z), std::min(occluder.boundsLow.w, corner.w)};
            occluder.boundsHigh = Vec4{std::max(occluder.boundsHigh.x, corner.x), std::max(occluder.boundsHigh.y, corner.y),
                                  std::max(occluder.boundsHigh.z, corner.z), std::max(occluder.boundsHigh.w, corner.w)};
        }
    }
}

// 0x823813D8
void RenderSpatial_SetFrustum(RenderSpatial* spatial, int32_t index, const Frustum* frustum)
{
    RenderSpatialFrustum& target = spatial->frustums[index];
    target.frustum = *frustum;
    for (int i = 0; i < 6; ++i)
    {
        const float* const plane = frustum->planes[i];
        target.planes[i] = Vec4{plane[0], plane[1], plane[2], -plane[3]};
    }
    for (SpatialGrid* const grid : spatial->grids)
        SpatialGrid_MarkCellsInFrustum(grid, index, target.planes, 0, grid->columns, 0, grid->layers, 0, grid->rows);
}

// 0x823814A8
void RenderSpatial_DrawOccluders(RenderSpatial* spatial, const Matrix44* view, const Matrix44* projection,
                             const Vec4* eye)
{
    for (int32_t i = 0; i < spatial->occluderCount; ++i)
    {
        RenderOccluder& occluder = spatial->occluders[i];
        occluder.isInView = Frustum_ClassifyAabb(spatial->frustums[2].planes, occluder.boundsLow, occluder.boundsHigh) != 0;
    }
    RenderOcclusionBuffer* const buffer = spatial->occlusionBuffer;
    buffer->view = *view;
    buffer->projection = *projection;
    buffer->viewProjection = Matrix44_Multiply(*view, *projection);
    buffer->eye = *eye;
    for (int i = 0; i < kBlocksAcross * kBlocksDown; ++i)
    {
        RenderOcclusionBlock& block = buffer->blocks[i];
        block.nearest = 256.0f;
        block.furthest = 256.0f;
        for (float& depth : block.depths)
            depth = 256.0f;
    }
    spatial->drawnOccluders = 0;
    for (int32_t i = 0; i < spatial->occluderCount; ++i)
    {
        if (spatial->occluders[i].isInView)
        {
            RenderOcclusionBuffer_DrawBox(buffer, spatial->occluders[i].corners);
            ++spatial->drawnOccluders;
        }
    }
}

// 0x82381778. The Xbox compares with v77, which it never sets here; it is taken as 0.
int32_t Frustum_ClassifyAabb(const Vec4* planes, const Vec4& min, const Vec4& max)
{
    bool outside = false;
    bool crossing = false;
    for (int i = 0; i < 6; ++i)
    {
        const Vec4& plane = planes[i];
        // The corner least along the plane's normal, and the one most along it.
        const Vec4 least{plane.x > 0.0f ? min.x : max.x, plane.y > 0.0f ? min.y : max.y,
                         plane.z > 0.0f ? min.z : max.z, 1.0f};
        const Vec4 most{plane.x > 0.0f ? max.x : min.x, plane.y > 0.0f ? max.y : min.y,
                        plane.z > 0.0f ? max.z : min.z, 1.0f};
        outside |= Dot4(plane, least) > 0.0f;
        crossing |= Dot4(plane, most) > 0.0f;
    }
    if (outside)
        return 0;
    return crossing ? 1 : 2;
}

// 0x82382130
SpatialGrid* SpatialGrid_Init(SpatialGrid* grid, const Vec4* min, const Vec4* max, const Vec4* spacing, float overlap)
{
    grid->boundsLow = *min;
    grid->boundsHigh = *max;
    grid->stateCount = 0;
    grid->overlap = overlap;
    grid->layers = 1;
    const float width = grid->boundsHigh.x - grid->boundsLow.x;
    const float depth = grid->boundsHigh.z - grid->boundsLow.z;
    grid->columns = static_cast<int32_t>(std::nearbyint(static_cast<double>(width / spacing->x) + 0.49999999));
    grid->cellSize.y = grid->boundsHigh.y - grid->boundsLow.y;
    grid->inverseCellSize.y = 1.0f / grid->cellSize.y;
    grid->cellSize.x = width / static_cast<float>(grid->columns);
    grid->rows = static_cast<int32_t>(std::nearbyint(static_cast<double>(depth / spacing->z) + 0.49999999));
    grid->inverseCellSize.x = 1.0f / grid->cellSize.x;
    grid->stateCount = static_cast<uint32_t>(grid->rows * grid->columns) * 4;
    grid->cellSize.z = depth / static_cast<float>(grid->rows);
    grid->inverseCellSize.z = 1.0f / grid->cellSize.z;
    grid->cells = static_cast<SpatialGridCell*>(Mem_Alloc(grid->stateCount > 0x3FFFFFFF ? 0xFFFFFFFF : grid->stateCount * 4));
    return grid;
}

// 0x82382290
void SpatialGrid_MarkCellsInFrustum(SpatialGrid* grid, int32_t index, const Vec4* planes, int32_t x0, int32_t x1, int32_t y0,
                             int32_t y1, int32_t z0, int32_t z1)
{
    Vec4 min, max;
    RangeBounds(grid, x0, y0, z0, x1, y1, z1, &min, &max);
    int32_t state = Frustum_ClassifyAabb(planes, min, max);
    if (!state)
        return;
    while (state != 2)
    {
        const int32_t width = x1 - x0;
        const int32_t depth = z1 - z0;
        if (width == 1 && depth == 1)
        {
            Cell(grid, x0, y0, z0).frustumStates[index] = 1;
            return;
        }
        const int32_t xSplit = width == 1 ? x0 : (x0 + x1) / 2;
        const int32_t zSplit = depth == 1 ? z0 : (z0 + z1) / 2;
        const int32_t xEnd = width == 1 ? x1 : (x0 + x1) / 2;
        const int32_t zEnd = depth == 1 ? z1 : (z0 + z1) / 2;
        SpatialGrid_MarkCellsInFrustum(grid, index, planes, x0, xEnd, y0, y1, z0, zEnd);
        SpatialGrid_MarkCellsInFrustum(grid, index, planes, xSplit, x1, y0, y1, z0, zEnd);
        SpatialGrid_MarkCellsInFrustum(grid, index, planes, x0, xEnd, y0, y1, zSplit, z1);
        // The last quarter goes round again.
        x0 = xSplit;
        z0 = zSplit;
        RangeBounds(grid, x0, y0, z0, x1, y1, z1, &min, &max);
        state = Frustum_ClassifyAabb(planes, min, max);
        if (!state)
            return;
    }
    for (int32_t z = z0; z < z1; ++z)
    {
        for (int32_t y = y0; y < y1; ++y)
        {
            for (int32_t x = x0; x < x1; ++x)
                Cell(grid, x, y, z).frustumStates[index] = 2;
        }
    }
}

// 0x82382780
bool SpatialGrid_CellContainsBox(const SpatialGrid* grid, const Vec4* extent, const Vec4* centre)
{
    const Vec4 low{centre->x - extent->x * 0.5f, centre->y - extent->y * 0.5f, centre->z - extent->z * 0.5f, 0.0f};
    const Vec4 high{centre->x + extent->x * 0.5f, centre->y + extent->y * 0.5f, centre->z + extent->z * 0.5f, 0.0f};
    int32_t x, y, z;
    SpatialGrid_PointToCell(grid, centre, &x, &y, &z);
    Vec4 min, max;
    SpatialGrid_CellBounds(grid, static_cast<uint32_t>(x), static_cast<uint32_t>(y), static_cast<uint32_t>(z), &min,
                           &max);
    return !(low.x < min.x || low.x > max.x || low.y < min.y || low.y > max.y || low.z < min.z || low.z > max.z ||
             high.x < min.x || high.x > max.x || high.y < min.y || high.y > max.y || high.z < min.z ||
             high.z > max.z);
}

// 0x823828A8. The Xbox clamps from below with v77, which it never sets here; it is taken as 0.
void SpatialGrid_PointToCell(const SpatialGrid* grid, const Vec4* point, int32_t* x, int32_t* y, int32_t* z)
{
    const float cx = std::floor((point->x - grid->boundsLow.x) * grid->inverseCellSize.x);
    const float cy = std::floor((point->y - grid->boundsLow.y) * grid->inverseCellSize.y);
    const float cz = std::floor((point->z - grid->boundsLow.z) * grid->inverseCellSize.z);
    *x = static_cast<int32_t>(std::max(std::min(cx, static_cast<float>(grid->columns - 1)), 0.0f));
    *y = static_cast<int32_t>(std::max(std::min(cy, static_cast<float>(grid->layers - 1)), 0.0f));
    *z = static_cast<int32_t>(std::max(std::min(cz, static_cast<float>(grid->rows - 1)), 0.0f));
}

// 0x82382998. Only x, y and z are written.
void SpatialGrid_CellBounds(const SpatialGrid* grid, uint32_t x, uint32_t y, uint32_t z, Vec4* min, Vec4* max)
{
    const float overlap = grid->overlap;
    min->x = (static_cast<float>(x) - overlap) * grid->cellSize.x + grid->boundsLow.x;
    min->y = (static_cast<float>(y) - overlap) * grid->cellSize.y + grid->boundsLow.y;
    min->z = (static_cast<float>(z) - overlap) * grid->cellSize.z + grid->boundsLow.z;
    max->x = (static_cast<float>(x + 1) + overlap) * grid->cellSize.x + grid->boundsLow.x;
    max->y = (static_cast<float>(y + 1) + overlap) * grid->cellSize.y + grid->boundsLow.y;
    max->z = (static_cast<float>(z + 1) + overlap) * grid->cellSize.z + grid->boundsLow.z;
}

// 0x82382AB0
void SpatialGrid_CollectSphereCells(const SpatialGrid* grid, const Vec4* centre, float radius, RenderIntVector* cells,
                                    int32_t index)
{
    const float overlap = grid->overlap;
    const Vec4 reach{overlap * grid->cellSize.x + radius, overlap * grid->cellSize.y + radius,
                     overlap * grid->cellSize.z + radius, overlap * grid->cellSize.w};
    const Vec4 low{centre->x - reach.x, centre->y - reach.y, centre->z - reach.z, centre->w - reach.w};
    const Vec4 high{centre->x + reach.x, centre->y + reach.y, centre->z + reach.z, centre->w + reach.w};
    int32_t x0, y0, z0, x1, y1, z1;
    SpatialGrid_PointToCell(grid, &low, &x0, &y0, &z0);
    SpatialGrid_PointToCell(grid, &high, &x1, &y1, &z1);
    for (int32_t x = x0; x <= x1; ++x)
    {
        for (int32_t y = y0; y <= y1; ++y)
        {
            for (int32_t z = z0; z <= z1; ++z)
            {
                Vec4 min, max;
                SpatialGrid_CellBounds(grid, static_cast<uint32_t>(x), static_cast<uint32_t>(y),
                                       static_cast<uint32_t>(z), &min, &max);
                if (Aabb_OverlapsSphere(centre, radius, &min, &max))
                    *RenderIntVector_PushBack(cells) = CellKey(index, x, y, z);
            }
        }
    }
}

// 0x821EE890
bool Aabb_OverlapsSphere(const Vec4* centre, float radius, const Vec4* min, const Vec4* max)
{
    auto outside = [](float value, float low, float high) {
        if (value < low)
            return (value - low) * (value - low);
        if (value > high)
            return (value - high) * (value - high);
        return 0.0f;
    };
    const float x = outside(centre->x, min->x, max->x);
    const float y = outside(centre->y, min->y, max->y);
    const float z = outside(centre->z, min->z, max->z);
    return z + y + x <= radius * radius;
}

// 0x8237AE68, on the list at 0x58. An empty pool gives a null node, written through on the Xbox.
int32_t SkipList_FindOrInsert(RendererLights* lights, const int32_t* handle,
                              RendererLight** light)
{
    RendererLightNode* const head = &lights->head;
    RendererLightNode* update[17];
    RendererLightNode* node = head;
    for (int32_t level = lights->topLevel; level >= 0; --level)
    {
        for (RendererLightNode* next = node->nextAtLevel[level]; next != head && next->handle < *handle;
             next = next->nextAtLevel[level])
            node = next;
        update[level] = node;
    }
    RendererLightNode* const found = node->nextAtLevel[0];
    if (found != head && found->handle == *handle)
    {
        *light = &found->light;
        return 0;
    }

    int32_t level = 0;
    for (;; ++level)
    {
        g_randomSeed = g_randomSeed * 1664525 + 1013904223;
        const float value = std::bit_cast<float>((g_randomSeed & 0x7FFFFF) | 0x3F800000);
        if (value - 1.0f >= 0.5f || level >= 16)
            break;
    }
    if (level > lights->topLevel)
    {
        for (int32_t i = lights->topLevel + 1; i <= level; ++i)
            update[i] = head;
        lights->topLevel = level;
    }

    BlockPool* const pool = lights->nodePool;
    RendererLightNode* added = nullptr;
    if (pool->freeCount > 0)
        added = reinterpret_cast<RendererLightNode*>(pool->free[--pool->freeCount]);
    if (added)
    {
        RenderIntVector& cells = added->light.cells;
        cells.growth = 4;
        auto* const block = static_cast<int32_t*>(Mem_Alloc(4 * sizeof(int32_t)));
        cells.first = block;
        cells.end = block;
        cells.capacityEnd = block + 4;
        cells.count = 0;
    }
    added->handle = *handle;
    for (int32_t i = 0; i <= level; ++i)
    {
        added->nextAtLevel[i] = update[i]->nextAtLevel[i];
        update[i]->nextAtLevel[i] = added;
    }
    *light = &added->light;
    ++lights->lightCount;
    return 1;
}

// 0x8237B070, on the list at 0x58.
int32_t SkipList_Erase(RendererLights* lights, int32_t handle)
{
    RendererLightNode* const head = &lights->head;
    RendererLightNode* update[17];
    RendererLightNode* node = head;
    for (int32_t level = lights->topLevel; level >= 0; --level)
    {
        for (RendererLightNode* next = node->nextAtLevel[level]; next != head && next->handle < handle;
             next = next->nextAtLevel[level])
            node = next;
        update[level] = node;
    }
    RendererLightNode* const found = node->nextAtLevel[0];
    if (found == head || found->handle != handle)
        return 0;
    for (int32_t level = 0; level <= lights->topLevel; ++level)
    {
        if (update[level]->nextAtLevel[level] != found)
            break;
        update[level]->nextAtLevel[level] = found->nextAtLevel[level];
    }
    while (lights->topLevel > 0 && head->nextAtLevel[lights->topLevel] == head)
        --lights->topLevel;
    --lights->lightCount;
    RenderIntVector& cells = found->light.cells;
    if (cells.first)
    {
        cells.end = cells.first;
        cells.count = 0;
        Mem_Free(cells.first);
    }
    BlockPool* const pool = lights->nodePool;
    pool->free[pool->freeCount++] = reinterpret_cast<uint8_t*>(found);
    return 1;
}

// 0x8237B770, on the list at 0x58. Gives every light's node back to the pool and empties the list.
void RendererLights_Reset(RendererLights* lights)
{
    RendererLightNode* const head = &lights->head;
    if (lights->lightCount)
    {
        for (RendererLightNode* node = head->nextAtLevel[0]; node != head;)
        {
            RendererLightNode* const next = node->nextAtLevel[0];
            RenderIntVector& cells = node->light.cells;
            if (cells.first)
            {
                cells.end = cells.first;
                cells.count = 0;
                Mem_Free(cells.first);
            }
            BlockPool* const pool = lights->nodePool;
            pool->free[pool->freeCount++] = reinterpret_cast<uint8_t*>(node);
            node = next;
        }
    }
    lights->topLevel = 0;
    lights->lightCount = 0;
    for (RendererLightNode*& next : head->nextAtLevel)
        next = head;
}

// 0x8237A2E0. The Xbox's hash map gets 2048 buckets and a load factor of 4; the pool holds 80 nodes.
RendererLights* RendererLights_Init(RendererLights* lights)
{
    new (lights) RendererLights;
    lights->cells.max_load_factor(4.0f);
    lights->cells.rehash(2048);
    lights->topLevel = 0;
    lights->lightCount = 0;
    RenderIntVector& cells = lights->head.light.cells;
    cells.growth = 4;
    auto* const block = static_cast<int32_t*>(Mem_Alloc(4 * sizeof(int32_t)));
    cells.first = block;
    cells.end = block;
    cells.capacityEnd = block + 4;
    cells.count = 0;
    lights->nodePool = BlockPool_Create(80, sizeof(RendererLightNode));
    RendererLights_Reset(lights);
    lights->lock.owner = 0;
    lights->lock.recursion = 0;
    lights->lock.event = nullptr;
    lights->lock.waiters = 0;
    return lights;
}

// 0x8237A410
void RendererLights_Destroy(RendererLights* lights)
{
    RecursiveLock_Enter(&lights->lock, 0, platform::CurrentThreadId() + 1);
    if (platform::Event* event = lights->lock.event.exchange(nullptr))
        platform::DestroyEvent(event);
    RendererLights_Reset(lights);
    BlockPool* const pool = lights->nodePool;
    Mem_Free(pool->data);
    Mem_Free(pool->free);
    Mem_Free(pool);
    RenderIntVector& cells = lights->head.light.cells;
    if (cells.first)
    {
        cells.end = cells.first;
        cells.count = 0;
        Mem_Free(cells.first);
    }
    lights->~RendererLights();
}

// 0x8237A6E0
void RendererLights_ApplyChanges(const RendererLightChanges* lists, RendererLights* lights,
                             const RenderSpatial* spatial)
{
    for (const int32_t* handle = lists->knownHandles; handle < lists->handlesEnd; ++handle)
    {
        if (RendererLight* const light = FindLight(lights, *handle))
        {
            RemoveFromCells(lights, light);
            SkipList_Erase(lights, *handle);
        }
    }

    for (const ChangedLight* item = lists->changedLights; item < lists->lightsEnd; ++item)
    {
        RendererLight* light;
        if (!SkipList_FindOrInsert(lights, &item->handle, &light))
            RemoveFromCells(lights, light);
        light->light = item->light;
        light->cells.end = light->cells.first;
        light->cells.count = 0;

        // The sphere it reaches: a point light's own, a narrow cone's around its far half, else about its axis.
        const ShaderLight& data = light->light;
        const Vec4 position{data.position[0], data.position[1], data.position[2], 0.0f};
        float radius = data.radiusOverRange / data.inverseRange;
        Vec4 centre = position;
        if (data.coneCosine != -2.0f)
        {
            float along;
            if (data.coneCosine >= 0.66745722f)
            {
                radius = radius / (data.coneCosine * 2.0f);
                along = radius;
            }
            else
            {
                along = data.coneCosine * radius;
                radius = Math_PolynomialSin(Math_Acos(data.coneCosine)) * radius;
            }
            centre = Vec4{data.direction[0] * along + position.x, data.direction[1] * along + position.y,
                          data.direction[2] * along + position.z, 0.0f};
        }
        for (int32_t i = 0; i < 3; ++i)
            SpatialGrid_CollectSphereCells(spatial->grids[i], &centre, radius, &light->cells, i);
        *RenderIntVector_PushBack(&light->cells) = -1;

        const int32_t* const end = light->cells.end;
        for (const int32_t* key = light->cells.first; key < end; ++key)
        {
            ScopedRecursiveLock lock(&lights->lock);
            LightGridCell& cell = lights->cells[*key];
            if (cell.lightCount < 6)
                cell.lights[cell.lightCount++] = light;
        }
    }
}

// 0x8237ACC0. Slots past the cell's lights read stale stack on the Xbox; here they are zero.
void RendererLights_SetCellConstants(RendererLights* lights, DrawContext* context, uint32_t count, int32_t cell)
{
    ShaderLight data[6] = {};
    uint32_t used = 0;
    {
        ScopedRecursiveLock lock(&lights->lock);
        const auto it = lights->cells.find(cell);
        if (it != lights->cells.end())
        {
            const LightGridCell& entry = it->second;
            for (; used < entry.lightCount && used < count; ++used)
                data[used] = entry.lights[used]->light;
            Render_SetPixelShaderConstantsCached(context, 83, &data[0].position[0], 3 * used);
        }
    }
    int32_t bools[6][2];
    for (uint32_t i = 0; i < 6; ++i)
    {
        bools[i][0] = i < used;
        bools[i][1] = data[i].coneCosine >= 0.0f;
    }
    if (Memory_Differs(&context->boolConstantCache[115], bools, sizeof(bools)))
    {
        std::memcpy(&context->boolConstantCache[115], bools, sizeof(bools));
        D3DDevice_SetBoolConstants(context->device, 115, &bools[0][0], 12);
    }
}

// 0x82382CC0
void RenderOcclusionBuffer_DrawBox(RenderOcclusionBuffer* buffer, const Vec4* corners)
{
    static constexpr int32_t kTriangles[12][3] = {{0, 1, 2}, {2, 1, 4}, {1, 5, 4}, {4, 5, 7}, {5, 3, 7}, {7, 3, 6},
                                                  {3, 0, 6}, {6, 0, 2}, {2, 4, 6}, {6, 4, 7}, {1, 0, 5}, {5, 0, 3}};
    const Matrix44 matrix = buffer->viewProjection;
    Vec4 clip[8];
    for (int i = 0; i < 8; ++i)
        clip[i] = TransformPoint(corners[i], matrix);
    for (const auto& triangle : kTriangles)
    {
        const Vec4 points[3] = {clip[triangle[0]], clip[triangle[1]], clip[triangle[2]]};
        Vec4 polygon[11];
        const int32_t count = Polygon_ClipToNearPlane(points, 3, polygon);
        RenderOcclusionBuffer_ProjectPoints(polygon, count, polygon);
        for (int32_t i = 2; i < count; ++i)
            RenderOcclusionBuffer_DrawTriangle(buffer, &polygon[i], &polygon[i - 1], &polygon[0]);
    }
}

// 0x82382EA8
int32_t RenderOcclusionBuffer_IsBoxVisible(const RenderOcclusionBuffer* buffer, const Vec4* min, const Vec4* max)
{
    // The faces' corners, each in the order the Xbox clips them.
    static constexpr int32_t kFaces[6][4] = {{0, 1, 2, 4}, {1, 5, 4, 7}, {5, 3, 7, 6},
                                             {3, 0, 6, 2}, {2, 4, 6, 7}, {1, 0, 5, 3}};
    constexpr float kMax = 3.4028235e38f;
    const Vec4& eye = buffer->eye;
    if (eye.x >= min->x && eye.x <= max->x && eye.y >= min->y && eye.y <= max->y && eye.z >= min->z &&
        eye.z <= max->z)
        return 1;

    const Vec4 size{max->x - min->x, max->y - min->y, max->z - min->z, max->w - min->w};
    const Matrix44 matrix = buffer->viewProjection;
    Vec4 points[8];
    for (int i = 0; i < 8; ++i)
    {
        const Vec4& unit = kUnitCubeCorners[i];
        const Vec4 corner{unit.x * size.x + min->x, unit.y * size.y + min->y, unit.z * size.z + min->z,
                          unit.w * size.w + min->w};
        points[i] = TransformPoint(corner, matrix);
    }
    Vec4 low{kMax, kMax, kMax, kMax};
    Vec4 high{-kMax, -kMax, -kMax, -kMax};
    auto take = [&](const Vec4& p) {
        low = Vec4{std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z), std::min(low.w, p.w)};
        high = Vec4{std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z), std::max(high.w, p.w)};
    };
    // The Xbox tests w's sign bit, so -0 counts as behind.
    bool inFront = true;
    for (const Vec4& point : points)
    {
        if (std::signbit(point.w))
        {
            inFront = false;
            break;
        }
    }
    if (inFront)
    {
        RenderOcclusionBuffer_ProjectPoints(points, 8, points);
        for (const Vec4& point : points)
            take(point);
    }
    else
    {
        for (const auto& face : kFaces)
        {
            const Vec4 quad[4] = {points[face[0]], points[face[1]], points[face[2]], points[face[3]]};
            Vec4 polygon[8];
            const int32_t count = Polygon_ClipToNearPlane(quad, 4, polygon);
            RenderOcclusionBuffer_ProjectPoints(polygon, count, polygon);
            for (int32_t i = 0; i < count; ++i)
                take(polygon[i]);
        }
    }
    return RenderOcclusionBuffer_IsRectVisible(buffer, &low, &high);
}

// 0x823832E8
int32_t Polygon_ClipToNearPlane(const Vec4* points, int32_t count, Vec4* out)
{
    int32_t written = 0;
    for (int32_t i = 0; i < count; ++i)
    {
        const Vec4& from = points[i];
        const Vec4& to = points[i + 1 < count ? i + 1 : 0];
        const bool fromIn = from.w >= 1.0f;
        const bool toIn = to.w >= 1.0f;
        if (fromIn != toIn)
        {
            const float t = (from.w - 1.0f) / (from.w - to.w);
            out[written++] = Vec4{(to.x - from.x) * t + from.x, (to.y - from.y) * t + from.y,
                                  (to.z - from.z) * t + from.z, (to.w - from.w) * t + from.w};
        }
        if (toIn)
            out[written++] = to;
    }
    return written;
}

// 0x823831B0
void RenderOcclusionBuffer_ProjectPoints(const Vec4* points, int32_t count, Vec4* out)
{
    const Vec4 scale{96.0f, -48.0f, 256.0f, 1.0f}; // unk_82E2DD70
    const Vec4 bias{96.0f, 48.0f, 0.0f, 0.0f};     // unk_82E2DD60
    for (int32_t i = 0; i < count; ++i)
    {
        const Vec4& p = points[i];
        const float inverse = 1.0f / p.w;
        out[i] = Vec4{p.x * inverse * scale.x + bias.x, p.y * inverse * scale.y + bias.y,
                      p.z * inverse * scale.z + bias.z, p.w * inverse * scale.w + bias.w};
    }
    for (int32_t i = 0; i < count; ++i)
    {
        float depth = out[i].z >= 0.0f ? out[i].z : 0.0f;
        out[i].z = depth - 256.0f >= 0.0f ? 256.0f : depth;
    }
}

// 0x823833C8. Half-space edges in 28.4 fixed point over 8 by 8 blocks.
void RenderOcclusionBuffer_DrawTriangle(RenderOcclusionBuffer* buffer, const Vec4* a, const Vec4* b, const Vec4* c)
{
    const int32_t x1 = static_cast<int32_t>(a->x * 16.0f + 0.5f);
    const int32_t y1 = static_cast<int32_t>(a->y * 16.0f + 0.5f);
    const int32_t x2 = static_cast<int32_t>(b->x * 16.0f + 0.5f);
    const int32_t y2 = static_cast<int32_t>(b->y * 16.0f + 0.5f);
    const int32_t x3 = static_cast<int32_t>(c->x * 16.0f + 0.5f);
    const int32_t y3 = static_cast<int32_t>(c->y * 16.0f + 0.5f);
    float depth = a->z - b->z >= 0.0f ? a->z : b->z;
    depth = depth - c->z >= 0.0f ? depth : c->z;
    depth = depth >= 0.0f ? depth : 0.0f;

    const int32_t dx12 = x1 - x2, dx23 = x2 - x3, dx31 = x3 - x1;
    const int32_t dy12 = y1 - y2, dy23 = y2 - y3, dy31 = y3 - y1;
    const int32_t c1 = dy12 * x1 - dx12 * y1;
    const int32_t c2 = dy23 * x2 - dx23 * y2;
    const int32_t c3 = dy31 * x3 - dx31 * y3;
    const int32_t fdx12 = dx12 << 4, fdx23 = dx23 << 4, fdx31 = dx31 << 4;
    const int32_t fdy12 = dy12 << 4, fdy23 = dy23 << 4, fdy31 = dy31 << 4;
    // How far each edge function rises and falls across a block.
    auto rise = [](int32_t fdx, int32_t fdy) { return (fdx > 0 ? fdx << 3 : 0) - (fdy < 0 ? fdy << 3 : 0); };
    const int32_t rise1 = rise(fdx12, fdy12);
    const int32_t rise2 = rise(fdx23, fdy23);
    const int32_t rise3 = rise(fdx31, fdy31);
    const int32_t fall1 = (dx12 << 7) - (dy12 << 7) - rise1;
    const int32_t fall2 = (dx23 << 7) - (dy23 << 7) - rise2;
    const int32_t fall3 = (dx31 << 7) - (dy31 << 7) - rise3;

    const int32_t minX = Clamp((std::min(std::min(x1, x2), x3) + 15) >> 4, kPixelsAcross);
    const int32_t minY = Clamp((std::min(std::min(y1, y2), y3) + 15) >> 4, kPixelsDown);
    const int32_t maxX = Clamp((std::max(std::max(x1, x2), x3) + 15) >> 4, kPixelsAcross);
    const int32_t maxY = Clamp((std::max(std::max(y1, y2), y3) + 15) >> 4, kPixelsDown);
    const int32_t blockX0 = minX / 8;
    const int32_t blockY0 = minY / 8;
    const int32_t blockX1 = Clamp(maxX / 8, kBlocksAcross - 1);
    const int32_t blockY1 = Clamp(maxY / 8, kBlocksDown - 1);

    for (int32_t by = blockY0; by <= blockY1; ++by)
    {
        const int32_t y0 = by * 8;
        for (int32_t bx = blockX0; bx <= blockX1; ++bx)
        {
            const int32_t x0 = bx * 8;
            int32_t e1 = 16 * y0 * dx12 - 16 * x0 * dy12 + c1;
            int32_t e2 = 16 * y0 * dx23 - 16 * x0 * dy23 + c2;
            int32_t e3 = 16 * y0 * dx31 - 16 * x0 * dy31 + c3;
            if (e1 + rise1 < 0 || e2 + rise2 < 0 || e3 + rise3 < 0)
                continue;
            RenderOcclusionBlock& block = buffer->blocks[by * kBlocksAcross + bx];
            if (block.furthest < depth)
                continue;
            if (e1 + fall1 > 0 && e2 + fall2 > 0 && e3 + fall3 > 0)
            {
                // Covered whole: a block all behind takes the depth outright.
                if (block.nearest > depth)
                {
                    for (float& pixel : block.depths)
                        pixel = depth;
                    block.furthest = depth;
                    block.nearest = depth;
                }
                if (block.nearest == depth)
                    continue;
            }
            block.nearest = block.nearest >= depth ? depth : block.nearest;
            block.furthest = block.furthest <= depth ? depth : block.furthest;
            float* row = block.depths;
            for (int iy = 0; iy < 8; ++iy)
            {
                int32_t f1 = e1, f2 = e2, f3 = e3;
                for (int ix = 0; ix < 8; ++ix)
                {
                    if (f1 >= 0 && f2 >= 0 && f3 >= 0)
                        row[ix] = row[ix] >= depth ? depth : row[ix];
                    f1 -= fdy12;
                    f2 -= fdy23;
                    f3 -= fdy31;
                }
                e1 += fdx12;
                e2 += fdx23;
                e3 += fdx31;
                row += 8;
            }
        }
    }
}

// 0x823838F8
int32_t RenderOcclusionBuffer_IsRectVisible(const RenderOcclusionBuffer* buffer, const Vec4* min, const Vec4* max)
{
    const float depth = min->z >= 0.0f ? min->z : 0.0f;
    const int32_t x0 = Clamp(static_cast<int32_t>(min->x), kPixelsAcross);
    const int32_t y0 = Clamp(static_cast<int32_t>(min->y), kPixelsDown);
    const int32_t x1 = Clamp(static_cast<int32_t>(max->x + 0.5f), kPixelsAcross);
    const int32_t y1 = Clamp(static_cast<int32_t>(max->y + 0.5f), kPixelsDown);
    const int32_t blockX0 = x0 / 8;
    const int32_t blockY0 = y0 / 8;
    const int32_t blockX1 = Clamp(x1 / 8, kBlocksAcross - 1);
    const int32_t blockY1 = Clamp(y1 / 8, kBlocksDown - 1);
    for (int32_t by = blockY0; by <= blockY1; ++by)
    {
        for (int32_t bx = blockX0; bx <= blockX1; ++bx)
        {
            const RenderOcclusionBlock& block = buffer->blocks[by * kBlocksAcross + bx];
            if (block.nearest >= depth)
                return 1;
            if (block.furthest < depth)
                continue;
            const int32_t column0 = Clamp(x0 - bx * 8, 8);
            const int32_t column1 = Clamp(x1 - bx * 8, 8);
            const int32_t row0 = Clamp(y0 - by * 8, 8);
            const int32_t row1 = Clamp(y1 - by * 8, 8);
            // The Xbox reads each row from its first pixel, as many as the columns span.
            for (int32_t row = row0; row < row1; ++row)
            {
                for (int32_t column = column0; column < column1; ++column)
                {
                    if (block.depths[row * 8 + (column - column0)] >= depth)
                        return 1;
                }
            }
        }
    }
    return 0;
}

// 0x82379490
void RendererDrawItem_CullBySphere(const RenderSpatial* spatial, RendererDrawItem* item, int32_t cell,
                   const int32_t* states, const Vec4* centre, float radius)
{
    item->gridCell = cell;
    for (int32_t frustum = 0; frustum < 4; ++frustum)
    {
        const int32_t state = states[frustum];
        if (!state)
            Shown(item, frustum) = 0;
        else if (state != 2 && SphereOutside(spatial->frustums[frustum].planes, *centre, radius))
            Shown(item, frustum) = 0;
        else
            Shown(item, frustum) = ViewVisible(spatial, item->entry, frustum, *centre, radius);
    }
}

// 0x823792D8
void RendererDrawItem_CullByBox(const RenderSpatial* spatial, RendererDrawItem* item, int32_t cell,
                             const int32_t* states, const Vec4* centre, const Vec4* min, const Vec4* max, float radius)
{
    item->gridCell = cell;
    const int32_t occlude = g_testsOcclusion;
    for (int32_t frustum = 0; frustum < 4; ++frustum)
    {
        const int32_t state = states[frustum];
        if (!state || (state != 2 && SphereOutside(spatial->frustums[frustum].planes, *centre, radius)))
        {
            Shown(item, frustum) = 0;
            continue;
        }
        const bool hidden = frustum == 2 && spatial->drawnOccluders && occlude &&
                            !RenderOcclusionBuffer_IsBoxVisible(spatial->occlusionBuffer, min, max);
        Shown(item, frustum) = !hidden;
    }
}

// 0x82378650
void RendererDrawItems_Cull(RendererDrawItems* items, int32_t viewport, const RenderSpatial* spatial,
                             int32_t frustum)
{
    for (int32_t i = 0; i < items->itemCounts[viewport]; ++i)
    {
        RendererDrawItem* const item = &items->items[viewport][i];
        const WorldDrawEntry* const entry = item->entry;
        const uint32_t flags = entry->flags[viewport];
        if (flags & 0x400)
            Shown(item, frustum) = 0;
        else if (frustum == 2 && (flags & 0x100000))
            item->isInView = 0;
        else if (flags & 2)
            Shown(item, frustum) = 1;
        else
            RendererDrawItem_CullBySphere(spatial, item, item->gridCell, CellStates(spatial, item->gridCell), &entry->center, entry->radius);
    }
}

// 0x82378788
void RendererDrawItems_AddModelParts(RendererDrawItems* items, const RenderSpatial* spatial, int32_t viewport,
                             const Matrix44& view, int32_t index, int32_t buffer)
{
    WorldDrawEntry* const entry = items->items[viewport][index].entry;
    if (entry->flags[viewport] & 0x400)
        return;
    ModelInstance* const model = entry->model;
    if (model->objectState.boxes && model->objectState.boxes->boxCount)
    {
        for (uint32_t i = 0; model->objectState.boxes && i < model->objectState.boxes->boxCount; ++i)
            RendererDrawItems_AddModelBox(items, spatial, model, &model->objectState, static_cast<int32_t>(i), viewport);
        entry->flags[0] |= 0x10000;
        entry->flags[1] |= 0x10000;
    }
    RendererDrawItems_AddAttachments(items, spatial, model, viewport, view, buffer);
}

// 0x823788C0. The Xbox takes the radius's root from an estimate.
void RendererDrawItems_AddModelBox(RendererDrawItems* items, const RenderSpatial* spatial, ModelInstance* model,
                             const ModelObjectState* block, int32_t box, int32_t viewport)
{
    const ModelBox& source = block->boxes->boxes[box];
    Vec4 extent, centre;
    BoxExtent(source.low, source.high, &extent, &centre);
    const int32_t id = source.cellId;
    const int32_t cell = RenderSpatial_FindGridCell(spatial, &extent, &centre);
    const int32_t* const states = CellStates(spatial, cell);
    const float radius = std::sqrt(extent.x * extent.x + extent.y * extent.y + extent.z * extent.z) * 0.5f;
    if (!AnyState(states) && !RayTracing_Reaches(items, viewport, spatial->cameraPosition, centre, radius))
        return;
    WorldDrawEntry* const entry = WorldDrawList_AddEntry(items->drawList);
    entry->model = model;
    *entry->frames = g_identityMatrix;
    entry->radius = radius;
    entry->center = centre;
    SetUnitScales(entry);
    entry->flags[0] |= 0x14000;
    entry->boxIndex = id;
    entry->flags[1] |= 0x14000;
    RendererDrawItem* const item = PushItem(items, viewport, entry);
    RendererDrawItem_CullBySphere(spatial, item, cell, states, &entry->center, entry->radius);
}

// 0x82378B10
void RendererDrawItems_AddAttachments(RendererDrawItems* items, const RenderSpatial* spatial, const ModelInstance* model,
                             int32_t viewport, const Matrix44& view, int32_t buffer)
{
    for (int32_t i = 0; i < model->steppedCount; ++i)
        RendererDrawItems_AddAttachment(items, spatial, model->steppedAttachments[i], viewport, view, buffer);
}

// 0x82378BC0. Box entries keep the cell set's states, not their boxes' own.
void RendererDrawItems_AddAttachment(RendererDrawItems* items, const RenderSpatial* spatial,
                             ModelInstanceAttachment* attachment, int32_t viewport, const Matrix44& view,
                             int32_t buffer)
{
    const uint32_t flags = attachment->flags;
    if ((flags & 0x10000000) || (flags & 0x8000000))
        return;
    // Near enough in view depth, its children stand in for it.
    if (attachment->firstChild && std::fabs(TransformPoint(attachment->centre, view).z) < attachment->childDistance)
    {
        const int32_t count = static_cast<int32_t>(attachment->lastChild - attachment->firstChild) + 1;
        for (int32_t i = 0; i < count; ++i)
            RendererDrawItems_AddAttachment(items, spatial, attachment->firstChild[i], viewport, view, buffer);
        return;
    }

    const Vec4 min = attachment->bufferLows[buffer];
    const Vec4 max = attachment->bufferHighs[buffer];
    const Vec4 centre = attachment->bufferCentres[buffer];
    const float radius = attachment->bufferRadii[buffer];
    int32_t cell = attachment->gridCell;
    if (cell == -1 || (flags & 0x80000000))
    {
        Vec4 extent, middle;
        BoxExtent(min, max, &extent, &middle);
        cell = RenderSpatial_FindGridCell(spatial, &extent, &middle);
        attachment->gridCell = cell;
    }
    const int32_t* const states = CellStates(spatial, cell);
    bool seen = states[0] || states[1] || states[3];
    if (!seen && states[2])
    {
        seen = true;
        if (g_dropsTinyItems)
        {
            const float dx = spatial->cameraPosition.x - centre.x;
            const float dy = spatial->cameraPosition.y - centre.y;
            const float dz = spatial->cameraPosition.z - centre.z;
            seen = radius / (dx * dx + dy * dy + dz * dz) * radius * 100.0f >= g_tiniestSeenSize;
        }
    }
    seen = seen || RayTracing_Reaches(items, viewport, spatial->cameraPosition, centre, radius);

    if (seen)
    {
        WorldDrawList* const list = items->drawList;
        ModelInstance* const model = attachment->instance;
        const int32_t frames = static_cast<int32_t>(attachment->lastFrame - attachment->firstFrame) + 1;
        if (flags & 0x20000000)
        {
            Matrix44* const placed = PlaceAt(list, attachment->centre);
            ModelBoxes* const boxes = model->objectState.boxes;
            for (uint32_t i = 0; boxes && i < boxes->boxCount; ++i)
            {
                ModelBox& box = boxes->boxes[i];
                const Vec4 boxMin = box.low;
                const Vec4 boxMax = box.high;
                const Vec4 boxCentre = box.centre;
                const float boxRadius = box.radius;
                int32_t boxCell = box.gridCell;
                const int32_t id = box.cellId;
                if (boxCell == -1)
                {
                    Vec4 extent, middle;
                    BoxExtent(boxMin, boxMax, &extent, &middle);
                    boxCell = RenderSpatial_FindGridCell(spatial, &extent, &middle);
                    box.gridCell = boxCell;
                }
                WorldDrawEntry* const entry = WorldDrawList_AddEntry(list);
                entry->frames = const_cast<Matrix44*>(attachment->firstFrame);
                entry->model = model;
                entry->radius = boxRadius;
                entry->matrix = placed;
                entry->center = boxCentre;
                entry->frameCount = frames;
                SetUnitScales(entry);
                entry->flags[0] |= 0x14000;
                entry->boxIndex = id;
                entry->flags[1] |= 0x14000;
                if (flags & 0x4000000)
                {
                    entry->flags[0] |= 0x100;
                    entry->flags[1] |= 0x100;
                }
                RendererDrawItem* const item = PushItem(items, viewport, entry);
                RendererDrawItem_CullByBox(spatial, item, boxCell, states, &boxCentre, &boxMin, &boxMax, boxRadius);
            }
        }
        else
        {
            WorldDrawEntry* const entry = WorldDrawList_AddEntry(list);
            entry->model = model;
            entry->frames = const_cast<Matrix44*>(attachment->firstFrame);
            entry->frameCount = frames;
            entry->matrix = PlaceAt(list, attachment->centre);
            entry->radius = radius;
            entry->center = centre;
            SetUnitScales(entry);
            entry->flags[0] |= 0x4000;
            entry->flags[1] |= 0x4000;
            if (flags & 0x4000000)
            {
                entry->flags[0] |= 0x100;
                entry->flags[1] |= 0x100;
            }
            RendererDrawItem* const item = PushItem(items, viewport, entry);
            RendererDrawItem_CullByBox(spatial, item, cell, states, &entry->center, &min, &max, entry->radius);
        }
    }

    if (flags & 0x40000000)
    {
        const ModelInstance* const model = attachment->instance;
        for (int32_t i = 0; i < model->steppedCount; ++i)
            RendererDrawItems_AddAttachment(items, spatial, model->steppedAttachments[i], viewport, view, buffer);
    }
}

// 0x82379748
void RendererDrawItems_SortByKey(RendererDrawItem* items, RendererDrawItem* scratch,
                             int32_t count)
{
    RendererDrawItem* from = items;
    RendererDrawItem* to = scratch;
    for (int32_t shift = 0; shift <= 8; shift += 8)
    {
        int32_t counts[256] = {};
        int32_t offsets[256] = {};
        for (int32_t i = 0; i < count; ++i)
            ++counts[(from[i].sortKey >> shift) & 0xFF];
        for (int32_t b = 1; b < 256; ++b)
            offsets[b] = offsets[b - 1] + counts[b - 1];
        for (int32_t i = 0; i < count; ++i)
            to[offsets[(from[i].sortKey >> shift) & 0xFF]++] = from[i];
        std::swap(from, to);
    }
}

// 0x82378018. Past 32 balls the rest of the items are left.
void RendererShadowBalls_Collect(RendererShadowBalls* balls, const RendererDrawItems* items,
                             const RendererFrameBuffer* buffer, int32_t viewport)
{
    balls->ballCounts[viewport] = 0;
    const int32_t count = items->itemCounts[viewport];
    const RendererViewFrame& frame = buffer->views[viewport];
    for (int32_t i = 0; i < count; ++i)
    {
        const RendererDrawItem& item = items->items[viewport][i];
        const WorldDrawEntry* const entry = item.entry;
        if ((!item.isInFirstCascade && !item.isInSecondCascade) || !item.isInView)
            continue;
        const auto* const chunk =
            static_cast<const ModelShadowBalls*>(Chunks(entry->model)->chunks[kModelShadowBallsSlot]);
        if ((entry->flags[viewport] & 0x20) || !chunk || !chunk->ballCount)
            continue;
        const Matrix44* frameMatrix = entry->frames;
        for (int32_t f = 0; f < entry->frameCount; ++f, ++frameMatrix)
        {
            for (uint32_t b = 0; b < chunk->ballCount; ++b)
            {
                const ModelShadowBall& source = chunk->balls[b];
                const Vec4 position{source.centre[0], source.centre[1], source.centre[2], 1.0f};
                Vec4 eye = TransformPoint(position, Matrix44_Multiply(*frameMatrix, frame.view));
                const int32_t used = balls->ballCounts[viewport];
                if (used >= 32)
                    return;
                balls->ballCounts[viewport] = used + 1;
                RenderShadowBall& ball = balls->balls[viewport][used];
                const float size = source.radius * source.fadeShare;
                const float scale = size + source.radius;
                const float inverse = 1.0f / size;
                eye.w = inverse;
                ball.viewCentre = eye;
                ball.radiusOverFade = inverse * source.radius;
                const Matrix44 local{{{scale, 0.0f, 0.0f, 0.0f},
                                      {0.0f, scale, 0.0f, 0.0f},
                                      {0.0f, 0.0f, scale, 0.0f},
                                      {source.centre[0], source.centre[1], source.centre[2], 1.0f}}};
                const Matrix44 worldView = Matrix44_Multiply(Matrix44_Multiply(local, *frameMatrix), frame.view);
                ball.worldViewTransposed = Matrix44_Transpose(worldView);
                ball.worldViewProjTransposed = Matrix44_Transpose(Matrix44_Multiply(worldView, frame.projection));
                ball.firstPixelShares = Vec4{source.firstPixelShare, 1.0f - source.firstPixelShare, 1.0f, 0.0f};
                ball.secondPixelShares = Vec4{source.secondPixelShare, 1.0f - source.secondPixelShare, 1.0f, 0.0f};
            }
        }
    }
}
