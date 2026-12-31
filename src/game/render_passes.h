#pragma once

#include <cstddef>
#include <cstdint>

#include "game/render_frame.h"

struct Array;
struct DrawContext;
struct ModelInstance;

// A block of equal segments the command buffers grow into, 20 bytes on the Xbox.
struct RenderMemoryBlock
{
    int32_t kind;         // 0x00, the kind: 1 for the big segments
    uint8_t* memory;      // 0x04, its physical memory
    uint32_t segmentSize; // 0x08, the segment size
    Array* segments;      // 0x0C, 8 bytes a segment: its owner and address
    Array* freeSegments;  // 0x10, the free segments, pointers into segments
};
// The workers' command buffer memory: blocks made from unk_82104E20 as they're asked for.
struct RenderMemoryPool
{
    Array* blocks;      // 0x00, the blocks
    int32_t bytesUsed;  // 0x04, the bytes handed out
    int32_t bytesTotal; // 0x08, the bytes in all its blocks
};
// A command buffer's share of a pool.
struct RenderMemoryPoolUser
{
    RenderMemoryPool* pool; // 0x00
    int32_t bytesUsed;      // 0x04
};

RenderMemoryPool* RenderMemoryPool_Init(RenderMemoryPool* pool); // 0x8237BB68
// A free segment of the kind holding at least *size bytes, owned by the user from now; *size becomes its size.
void* RenderMemoryPool_TakeSegment(RenderMemoryPool* pool, int32_t kind, RenderMemoryPoolUser* user,
                                                uint32_t* size); // 0x8237BCC8
// Hands every segment the user owns back to its block.
void RenderMemoryPoolUser_ReturnSegments(RenderMemoryPoolUser* user); // 0x82377E88
// The command buffer's three callbacks: a segment, give them all back, and the pool's use.
void* RenderCommandBuffer_AllocateSegment(RenderMemoryPoolUser* user, uint32_t flags, uint32_t* size); // 0x82377F90
void RenderCommandBuffer_ReleaseSegments(RenderMemoryPoolUser* user);                                 // 0x82377FF8
void RenderCommandBuffer_MeasurePool(RenderMemoryPoolUser* user, int32_t* used, int32_t* capacity); // 0x82378000

extern RenderMemoryPool* g_workerPools[2]; // one per worker, made by RenderTargetsUser_Init
extern DrawContext* g_workerContexts[2];   // the workers' draw contexts, made by RenderTargetsUser_Init
// Per worker, stencil bits: g_setStencilBits's go in stencilMasks's byte 3 (the reference), both arrays' in byte 1.
extern uint32_t g_maskedStencilBits[2];
extern uint32_t g_setStencilBits[2];
struct D3DDevice;
void StencilBits_BeginSetting(D3DDevice* device, uint32_t bits, int32_t worker); // 0x8249FE70
void StencilBits_EndSetting(D3DDevice* device, uint32_t bits, int32_t worker); // 0x8249FF38
void StencilBits_BeginClearing(D3DDevice* device, uint32_t bits, int32_t worker); // 0x824A0010
void StencilBits_EndClearing(D3DDevice* device, uint32_t bits, int32_t worker); // 0x824A00C8
void StencilBits_Reset(D3DDevice* device, int32_t worker);                         // 0x824A0190

// A D3D command buffer header, 0xB8 bytes from XMemAlloc, that grows through the callbacks at 0xAC.
struct RenderCommandBuffer
{
    uint32_t magic;      // 0x00, 0x500009
    uint32_t references; // 0x04, 1
    uint8_t unk08[0xC];
    uint32_t unk14; // 0xFFFF0000
    uint8_t unk18[0x8C];
    RenderMemoryPoolUser* poolUser; // 0xA4, what the callbacks are handed
    uint32_t unkA8;              // 0xA8, 0x2000
    void* (*allocateSegment)(RenderMemoryPoolUser* user, uint32_t flags, uint32_t* size); // 0xAC
    void (*releaseSegments)(RenderMemoryPoolUser* user); // 0xB0
    void (*measurePool)(RenderMemoryPoolUser* user, int32_t* used, int32_t* capacity); // 0xB4
};

// The empty job: once it has run, the worker is idle. Vtable 0x8211E65C.
class EmptyTask : public WorkerTask
{
public:
    ~EmptyTask() override = default; // 0x8237CB18, the deleting form
    void Run() override {}           // 0x826B9BD0

    static void* operator new(size_t size) noexcept; // Mem_Alloc
    static void operator delete(void* block);       // Mem_Free
};

// Waits for another task. Vtable 0x8211E664.
class AwaitWorkerTask : public WorkerTask
{
public:
    explicit AwaitWorkerTask(WorkerTask* task) : awaitedTask(task) {}
    ~AwaitWorkerTask() override = default; // 0x8237CB70, the deleting form
    void Run() override;                   // 0x8237CBC8

    static void* operator new(size_t size) noexcept; // Mem_Alloc
    static void operator delete(void* block);       // Mem_Free

    WorkerTask* awaitedTask; // 0x28, the task waited for
};

// Moves the worker's draw-context counts and pool use into the buffer's workerStats. Vtable 0x8211E654.
class RendererStatsTask : public WorkerTask
{
public:
    RendererStatsTask(RendererFrameBuffer* buffer, RendererTargets* targets, int32_t worker)
        : buffer(buffer), targets(targets), worker(worker)
    {
    }
    ~RendererStatsTask() override = default; // 0x8237C9F8, the deleting form
    void Run() override;                     // 0x8237CA50

    static void* operator new(size_t size) noexcept; // Mem_Alloc
    static void operator delete(void* block);       // Mem_Free

    RendererFrameBuffer* buffer; // 0x28, the buffer
    RendererTargets* targets;    // 0x2C, its render targets
    int32_t worker;              // 0x30, the worker
};

// A renderer pass: a worker records it into its own command buffer with the worker's draw context. With no targets
// it has neither. Vtable 0x8211E674; its Run is pure.
class RendererPass : public WorkerTask
{
public:
    RendererPass(RendererFrameBuffer* buffer, RendererDrawItems* items, RendererLights* lights,
                  int32_t viewport, RendererTargets* targets, int32_t worker); // 0x8237CC60
    ~RendererPass() override; // 0x8237CDB8, the deleting form of 0x8237CE10

    static void* operator new(size_t size) noexcept; // Mem_Alloc
    static void operator delete(void* block);       // Mem_Free

    RendererFrameBuffer* buffer = nullptr;    // 0x28, the buffer it draws from
    RendererDrawItems* drawItems = nullptr;   // 0x2C, its draw items
    RendererLights* lights = nullptr;         // 0x30, the renderer's lights, or null
    int32_t viewport = 0;                     // 0x34, the viewport
    RenderCommandBuffer** commands = nullptr; // 0x38, the commands it recorded
    RenderMemoryPoolUser* poolUser = nullptr; // 0x3C
    RendererTargets* targets = nullptr;       // 0x40, the buffer's render targets
    DrawContext* context = nullptr;           // 0x44, the worker's draw context
    int32_t worker = 0;                       // 0x48, the worker
};

// Starts recording into the command buffer: the main tiles unless untiled or with one tile, and with the tiling
// rects when asked.
void RenderCommandBuffer_BeginOnScreen(RenderCommandBuffer* const* commands, D3DDevice* device, int32_t untiled, int32_t tiled); // 0x823A8798
// Stops recording; when that fails the buffer is begun and ended again empty.
void RenderCommandBuffer_End(RenderCommandBuffer* const* commands, D3DDevice* device); // 0x823A8910

// The draw context keeps the five vectors; viewLightDirection is the first turned by its view.
void DrawContext_SetLights(DrawContext* context, const Vec4& direction, const Vec4& lightColour, const Vec4& secondLightDirection, const Vec4& secondLightColour,
                   const Vec4& ambientColour); // 0x823742D0
float Plane_GetDistanceToPoint(const float* plane, const Vec4* point); // 0x82C4EA28
// 0 when the sphere is past one of the frustum's planes, which *plane then names; 2 inside them all, else 1.
int32_t Frustum_ClassifySphere(const Frustum* frustum, const Vec4* centre, float radius,
                                                  uint8_t* plane); // 0x82A03C98

// Makes the viewport's pass tasks in both buffers once.
void WorldRenderer_CreatePasses(WorldRenderer* renderer, int32_t viewport); // 0x821B95A8
