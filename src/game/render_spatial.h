#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/camera.h"

struct DrawContext;
struct ModelInstance;
struct RenderSpatial;
struct RendererLights;
struct RendererLightChanges;
struct RendererLight;

// A growing array of ints, 20 bytes on the Xbox.
struct RenderIntVector
{
    int32_t* first;       // 0x00, the ints
    int32_t* end;         // 0x04, their end
    int32_t* capacityEnd; // 0x08, the end of their storage
    int32_t growth;       // 0x0C, how many it grows by
    int32_t count;        // 0x10, how many
};
// A new int at the end; the vector grows by its growth when full.
int32_t* RenderIntVector_PushBack(RenderIntVector* vector); // 0x82382C28

// A grid cell's state for each of the four frustums: 0 outside, 1 partly inside, 2 inside.
struct SpatialGridCell
{
    int32_t frustumStates[4]; // 0x00
};

// Cells over the level's box, one cell high; 96 bytes on the Xbox.
struct SpatialGrid
{
    Vec4 boundsLow;       // 0x00, the box's min
    Vec4 boundsHigh;      // 0x10, its max
    Vec4 cellSize;        // 0x20, a cell's size
    Vec4 inverseCellSize; // 0x30, one over it
    float overlap;        // 0x40, how far a cell's bounds reach past it, in cells
    int32_t columns;      // 0x44, the cells across x
    int32_t layers;       // 0x48, across y: 1
    int32_t rows;         // 0x4C, across z
    SpatialGridCell* cells; // 0x50
    uint32_t stateCount;    // 0x54, the ints cells holds
    uint8_t unk58[8];
};

// A grid's cell size and overlap, 32 bytes on the Xbox.
struct SpatialGridSpacing
{
    Vec4 cellSize; // 0x00, the cell size
    float overlap; // 0x10, the overlap
    uint8_t unk14[0xC];
};
extern const SpatialGridSpacing kGridSpacings[3]; // 100, 200 and 1000 units, overlapping by 0.33

// An occluder box of the level model, 176 bytes on the Xbox.
struct RenderOccluder
{
    Vec4 boundsLow;   // 0x00, its bounds' min
    Vec4 boundsHigh;  // 0x10, their max
    Vec4 corners[8];  // 0x20, its corners
    int32_t isInView; // 0xA0, it is in the view frustum
    uint8_t unkA4[0xC];
};
// One of the level model's occluders in its chunk at slot 20, 36 bytes.
struct ModelOccluder
{
    float size[3];     // 0x00, its size
    float angles[3];   // 0x0C, its pitch, yaw and roll
    float position[3]; // 0x18, its position
};
// One of a model's shadow balls in its chunk at slot 19, 28 bytes.
struct ModelShadowBall
{
    float centre[3];        // 0x00, its centre
    float radius;           // 0x0C
    float fadeShare;        // 0x10, the ball is radius times this and one across
    float firstPixelShare;  // 0x14, pixel constant 8's x
    float secondPixelShare; // 0x18, pixel constant 9's x
};
struct ModelShadowBalls
{
    uint32_t ballCount;       // 0x00, the count
    ModelShadowBall balls[1]; // 0x04
};

// A frustum the grids are sorted against, 272 bytes on the Xbox.
struct RenderSpatialFrustum
{
    Vec4 planes[6];  // 0x00, its planes, frustum's with the distances negated back
    Frustum frustum; // 0x60
    uint8_t unk108[8];
};

// An 8 by 8 block of the depth buffer, 264 bytes.
struct RenderOcclusionBlock
{
    float nearest;    // 0x00, the nearest depth in it
    float furthest;   // 0x04, the furthest
    float depths[64]; // 0x08, by row
};
// The view's software depth buffer the occluders are drawn into: 24 by 12 blocks over 192 by 96 pixels, depths 0 to
// 256. 224 bytes on the Xbox.
struct RenderOcclusionBuffer
{
    Matrix44 view;                // 0x00, the view
    Matrix44 projection;          // 0x40, the projection
    Matrix44 viewProjection;      // 0x80, the view times the projection
    Vec4 eye;                     // 0xC0, the eye
    RenderOcclusionBlock* blocks; // 0xD0, 288 blocks
    uint8_t unkD4[0xC];
};
extern const Vec4 kUnitCubeCorners[8]; // a unit cube's corners

// Draws the box's twelve triangles into the depth buffer.
void RenderOcclusionBuffer_DrawBox(RenderOcclusionBuffer* buffer, const Vec4* corners); // 0x82382CC0
// The box is seen past the depth buffer, or holds the eye.
int32_t RenderOcclusionBuffer_IsBoxVisible(const RenderOcclusionBuffer* buffer, const Vec4* min, const Vec4* max); // 0x82382EA8
// Clips the polygon to w of 1 and up; how many points it gives.
int32_t Polygon_ClipToNearPlane(const Vec4* points, int32_t count, Vec4* out); // 0x823832E8
// Divides by w and scales to the buffer's pixels, with the depth kept between 0 and 256.
void RenderOcclusionBuffer_ProjectPoints(const Vec4* points, int32_t count, Vec4* out); // 0x823831B0
// Draws the triangle at its furthest depth, keeping the nearer depth in each pixel it covers.
void RenderOcclusionBuffer_DrawTriangle(RenderOcclusionBuffer* buffer, const Vec4* a, const Vec4* b, const Vec4* c); // 0x823833C8
// A pixel of the screen box holds a depth no nearer than the box's.
int32_t RenderOcclusionBuffer_IsRectVisible(const RenderOcclusionBuffer* buffer, const Vec4* min, const Vec4* max); // 0x823838F8

struct RendererDrawItem;
extern int32_t g_testsOcclusion; // 1: test what passes the view frustum against the depth buffer
extern int32_t g_dropsTinyItems; // 1: drop what looks too small
extern float g_tiniestSeenSize;  // how small that is
extern const int32_t kPartlyInEveryFrustum[4]; // a cell partly in every frustum, for an item with none
// Sets the item's cell and which of the four frustums it is seen in.
void RendererDrawItem_CullBySphere(const RenderSpatial* spatial, RendererDrawItem* item, int32_t cell,
                   const int32_t* states, const Vec4* centre, float radius); // 0x82379490
// The same for a box: only frustum 2 tests the depth buffer, with the box, and nothing is too small.
void RendererDrawItem_CullByBox(const RenderSpatial* spatial, RendererDrawItem* item, int32_t cell,
                             const int32_t* states, const Vec4* centre, const Vec4* min, const Vec4* max,
                             float radius); // 0x823792D8

struct ModelInstanceAttachment;
struct ModelObjectState;
struct RenderSpatial;
struct RendererFrameBuffer;
struct RendererDrawItems;
struct RendererShadowBalls;
// Sets which items the frustum sees: by their flags, else by their cell and sphere.
void RendererDrawItems_Cull(RendererDrawItems* items, int32_t viewport, const RenderSpatial* spatial,
                             int32_t frustum); // 0x82378650
// Adds an item's model boxes as items of their own, then its attachments; the view is taken by value on the Xbox.
void RendererDrawItems_AddModelParts(RendererDrawItems* items, const RenderSpatial* spatial, int32_t viewport,
                             const Matrix44& view, int32_t index, int32_t buffer); // 0x82378788
// Adds one model box as an item when a frustum may see its cell.
void RendererDrawItems_AddModelBox(RendererDrawItems* items, const RenderSpatial* spatial, ModelInstance* model,
                             const ModelObjectState* block, int32_t box, int32_t viewport); // 0x823788C0
// Adds each of the model's stepped attachments; the Xbox takes its attachments, not the model.
void RendererDrawItems_AddAttachments(RendererDrawItems* items, const RenderSpatial* spatial, const ModelInstance* model,
                             int32_t viewport, const Matrix44& view, int32_t buffer); // 0x82378B10
// Adds the attachment as an item, or its boxes, or its children when it is near.
void RendererDrawItems_AddAttachment(RendererDrawItems* items, const RenderSpatial* spatial,
                             ModelInstanceAttachment* attachment, int32_t viewport, const Matrix44& view,
                             int32_t buffer); // 0x82378BC0
// A stable sort of the items by their sortKey, low byte first.
void RendererDrawItems_SortByKey(RendererDrawItem* items, RendererDrawItem* scratch,
                             int32_t count); // 0x82379748
// Places the shadow balls of each item seen in a cascade and the view, from its model's chunk 26.
void RendererShadowBalls_Collect(RendererShadowBalls* balls, const RendererDrawItems* items,
                             const RendererFrameBuffer* buffer, int32_t viewport); // 0x82378018

// 0x30 in a renderer, one per viewport: the level's grids, frustums and occluders. 0x5CC0 bytes on the Xbox.
struct RenderSpatial
{
    Vec4 levelLow;  // 0x00, the level model's box min
    Vec4 levelHigh; // 0x10, its max
    uint8_t unk20[0x20];
    Vec4 cameraPosition; // 0x40, the camera's position
    uint8_t unk50[0x10];
    RenderSpatialFrustum frustums[4]; // 0x60: shadow cascades 0 and 1, the view, the shadow tile
    const ModelInstance* levelModel;  // 0x4A0, the level model the grids are for
    SpatialGrid* grids[3];            // 0x4A4, by kGridSpacings
    RenderOccluder occluders[128];    // 0x4B0
    int32_t occluderCount;            // 0x5CB0, the occluder count
    int32_t drawnOccluders;           // 0x5CB4, how many were drawn
    RenderOcclusionBuffer* occlusionBuffer; // 0x5CB8
};

RenderSpatial* RenderSpatial_Init(RenderSpatial* spatial); // 0x82381250
// The cell of the first grid whose cell holds the whole box, as (grid, x, y, z) bytes; -1 for none.
int32_t RenderSpatial_FindGridCell(const RenderSpatial* spatial, const Vec4* extent, const Vec4* centre); // 0x823816E0
// Remakes the grids over the level model's box when it is not empty.
void RenderSpatial_RecreateGrids(RenderSpatial* spatial, const ModelInstance* level); // 0x82381818
// Places the level model's occluders.
void RenderSpatial_LoadOccluders(RenderSpatial* spatial, const ModelInstance* level); // 0x82381958
// Takes the frustum and marks each grid's cells against it.
void RenderSpatial_SetFrustum(RenderSpatial* spatial, int32_t index, const Frustum* frustum); // 0x823813D8
// Sets up the depth buffer for the view and draws the occluders inside the view frustum.
void RenderSpatial_DrawOccluders(RenderSpatial* spatial, const Matrix44* view, const Matrix44* projection,
                             const Vec4* eye); // 0x823814A8
// 0 when the box is outside one of the six planes, 2 inside them all, else 1.
int32_t Frustum_ClassifyAabb(const Vec4* planes, const Vec4& min, const Vec4& max); // 0x82381778

SpatialGrid* SpatialGrid_Init(SpatialGrid* grid, const Vec4* min, const Vec4* max, const Vec4* spacing,
                              float overlap); // 0x82382130
// Marks the cells of the range for the frustum, halving it in x and z until a part is all in or out.
void SpatialGrid_MarkCellsInFrustum(SpatialGrid* grid, int32_t index, const Vec4* planes, int32_t x0, int32_t x1, int32_t y0,
                             int32_t y1, int32_t z0, int32_t z1); // 0x82382290
bool SpatialGrid_CellContainsBox(const SpatialGrid* grid, const Vec4* extent, const Vec4* centre); // 0x82382780
void SpatialGrid_PointToCell(const SpatialGrid* grid, const Vec4* point, int32_t* x, int32_t* y,
                             int32_t* z); // 0x823828A8
// The cell's bounds, widened by the overlap.
void SpatialGrid_CellBounds(const SpatialGrid* grid, uint32_t x, uint32_t y, uint32_t z, Vec4* min,
                            Vec4* max); // 0x82382998
// Adds the keys of the cells the sphere reaches.
void SpatialGrid_CollectSphereCells(const SpatialGrid* grid, const Vec4* centre, float radius, RenderIntVector* cells,
                                    int32_t index); // 0x82382AB0
bool Aabb_OverlapsSphere(const Vec4* centre, float radius, const Vec4* min, const Vec4* max); // 0x821EE890

// The renderer's lights by handle: 1 when the handle was added, 0 when it was there; *light is its copy.
int32_t SkipList_FindOrInsert(RendererLights* lights, const int32_t* handle,
                              RendererLight** light); // 0x8237AE68
int32_t SkipList_Erase(RendererLights* lights, int32_t handle); // 0x8237B070
void RendererLights_Reset(RendererLights* lights); // 0x8237B770
// Builds the light cache in place; RendererLights_Destroy tears it down.
RendererLights* RendererLights_Init(RendererLights* lights); // 0x8237A2E0
void RendererLights_Destroy(RendererLights* lights);         // 0x8237A410
// Drops the removed lights from their cells and puts the changed ones in the cells they reach.
void RendererLights_ApplyChanges(const RendererLightChanges* lists, RendererLights* lights,
                             const RenderSpatial* spatial); // 0x8237A6E0
// Sets pixel constants 83 on to the cell's first lights, and bool constants 115 on to which are set and spot lights.
void RendererLights_SetCellConstants(RendererLights* lights, DrawContext* context, uint32_t count,
                            int32_t cell); // 0x8237ACC0
