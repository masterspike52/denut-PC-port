#include "game/render_passes.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <utility>

#include "core/array.h"
#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/memory.h"
#include "core/xmem.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/entity_math.h"
#include "game/fx_systems.h"
#include "game/global_shaders.h"
#include "game/graphics_quality.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/occlusion.h"
#include "game/picture_motion.h"
#include "game/post_process.h"
#include "game/ray_tracing.h"
#include "game/volume_clouds.h"
#include "game/water_render.h"
#include "game/water_surface.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "platform/platform.h"

RenderMemoryPool* g_workerPools[2]; // 0x82E199AC
DrawContext* g_workerContexts[2];   // 0x82E199B4

namespace
{
// unk_82104E20: the shapes blocks are made in, {kind, segment size, segments}.
struct RenderMemoryBlockShape
{
    int32_t kind;
    uint32_t size;
    int32_t count;
};
constexpr RenderMemoryBlockShape kBlockShapes[4] = {{0, 0x2080, 8}, {0, 0x2000, 8}, {0, 0x4200, 8}, {1, 0x8000, 0x20}};

// A segment of a block: who holds it and where it is.
struct RenderMemorySegment
{
    RenderMemoryPoolUser* owner; // 0x00
    uint8_t* address;            // 0x04
};

RenderMemoryBlock* BlockAt(const RenderMemoryPool* pool, uint32_t index)
{
    return *reinterpret_cast<RenderMemoryBlock**>(pool->blocks->begin + pool->blocks->elementSize * index);
}

// Inlined on the Xbox: a block of the shape with every segment free.
RenderMemoryBlock* CreateBlock(const RenderMemoryBlockShape& shape)
{
    auto* const block = static_cast<RenderMemoryBlock*>(Mem_Alloc(sizeof(RenderMemoryBlock)));
    if (!block)
        return nullptr;
    block->kind = shape.kind;
    block->memory = nullptr;
    block->segmentSize = shape.size;
    block->segments = nullptr;
    block->freeSegments = nullptr;
    block->segments = Array_Create(sizeof(RenderMemorySegment), static_cast<uint32_t>(shape.count));
    block->freeSegments = Array_Create(sizeof(RenderMemorySegment*), static_cast<uint32_t>(shape.count));
    block->memory = static_cast<uint8_t*>(XMem_AllocPhysical(shape.size * static_cast<uint32_t>(shape.count), 128, 0x404));
    for (int32_t left = shape.count; left > 0; --left)
    {
        auto* const segment = static_cast<RenderMemorySegment*>(Array_Push(&block->segments));
        segment->owner = nullptr;
        segment->address = block->memory + (Array_Count(block->segments) - 1) * block->segmentSize;
        *static_cast<RenderMemorySegment**>(Array_Push(&block->freeSegments)) = segment;
    }
    return block;
}

void AddBlock(RenderMemoryPool* pool, const RenderMemoryBlockShape& shape)
{
    RenderMemoryBlock* const block = CreateBlock(shape);
    *static_cast<RenderMemoryBlock**>(Array_Push(&pool->blocks)) = block;
    pool->bytesTotal += static_cast<int32_t>(Array_Count(block->segments) * block->segmentSize);
}

// IEEE half precision rounded to nearest even, as vpkd3d128's float16 pack gives it.
uint16_t FloatToHalf(float value)
{
    const uint32_t bits = std::bit_cast<uint32_t>(value);
    const uint32_t sign = (bits >> 16) & 0x8000u;
    const uint32_t biased = (bits >> 23) & 0xFFu;
    uint32_t mantissa = bits & 0x7FFFFFu;
    if (biased == 0xFFu)
        return static_cast<uint16_t>(sign | 0x7C00u | (mantissa ? 0x200u : 0u));
    const int32_t exponent = static_cast<int32_t>(biased) - 127 + 15;
    if (exponent >= 31)
        return static_cast<uint16_t>(sign | 0x7C00u);
    uint32_t shift = 13;
    uint32_t half = static_cast<uint32_t>(exponent) << 10;
    if (exponent <= 0)
    {
        if (exponent < -10)
            return static_cast<uint16_t>(sign);
        mantissa |= 0x800000u;
        shift = static_cast<uint32_t>(14 - exponent);
        half = 0;
    }
    half |= mantissa >> shift;
    const uint32_t rest = mantissa & ((1u << shift) - 1u);
    const uint32_t halfway = 1u << (shift - 1u);
    if (rest > halfway || (rest == halfway && (half & 1u)))
        ++half;
    return static_cast<uint16_t>(sign | half);
}
} // namespace

// 0x8237BB68
RenderMemoryPool* RenderMemoryPool_Init(RenderMemoryPool* pool)
{
    pool->bytesUsed = 0;
    pool->bytesTotal = 0;
    pool->blocks = Array_Create(sizeof(RenderMemoryBlock*), 1);
    for (const RenderMemoryBlockShape& shape : kBlockShapes)
        AddBlock(pool, shape);
    return pool;
}

// 0x8237BCC8. With no block to spare, one is made in the first shape that fits, or null is returned.
void* RenderMemoryPool_TakeSegment(RenderMemoryPool* pool, int32_t kind, RenderMemoryPoolUser* user,
                                                uint32_t* size)
{
    for (;;)
    {
        const uint32_t count = Array_Count(pool->blocks);
        for (uint32_t i = 0; i < count; ++i)
        {
            RenderMemoryBlock* const block = BlockAt(pool, i);
            if (block->segmentSize < *size || block->kind != kind || !Array_Count(block->freeSegments))
                continue;
            *size = block->segmentSize;
            pool->bytesUsed += static_cast<int32_t>(block->segmentSize);
            Array* const free = block->freeSegments;
            if (!Array_Count(free))
                return nullptr;
            free->end -= free->elementSize;
            RenderMemorySegment* const segment = *reinterpret_cast<RenderMemorySegment**>(free->end);
            segment->owner = user;
            return segment->address;
        }
        const RenderMemoryBlockShape* shape = nullptr;
        for (const RenderMemoryBlockShape& candidate : kBlockShapes)
        {
            if (*size <= candidate.size && kind == candidate.kind)
            {
                shape = &candidate;
                break;
            }
        }
        if (!shape)
            return nullptr;
        AddBlock(pool, *shape);
    }
}

// 0x82377E88
void RenderMemoryPoolUser_ReturnSegments(RenderMemoryPoolUser* user)
{
    RenderMemoryPool* const pool = user->pool;
    for (uint32_t i = 0; i < Array_Count(pool->blocks); ++i)
    {
        RenderMemoryBlock* const block = BlockAt(pool, i);
        int32_t freed = 0;
        for (uint32_t j = 0; j < Array_Count(block->segments); ++j)
        {
            auto* const segment =
                reinterpret_cast<RenderMemorySegment*>(block->segments->begin + block->segments->elementSize * j);
            if (segment->owner == user)
            {
                segment->owner = nullptr;
                *static_cast<RenderMemorySegment**>(Array_Push(&block->freeSegments)) = segment;
                ++freed;
            }
        }
        pool->bytesUsed -= static_cast<int32_t>(block->segmentSize) * freed;
    }
    user->bytesUsed = 0;
}

// 0x82377F90. Flags bit 0 clear asks for the small kind.
void* RenderCommandBuffer_AllocateSegment(RenderMemoryPoolUser* user, uint32_t flags, uint32_t* size)
{
    uint32_t got = *size;
    void* const segment = RenderMemoryPool_TakeSegment(user->pool, (flags & 1) == 0, user, &got);
    *size = segment ? got : 0;
    return segment;
}

// 0x82377FF8
void RenderCommandBuffer_ReleaseSegments(RenderMemoryPoolUser* user)
{
    RenderMemoryPoolUser_ReturnSegments(user);
}

// 0x82378000
void RenderCommandBuffer_MeasurePool(RenderMemoryPoolUser* user, int32_t* used, int32_t* capacity)
{
    const int32_t total = user->pool->bytesTotal;
    *used = user->bytesUsed;
    *capacity = total;
}

// 0x8237CC60
RendererPass::RendererPass(RendererFrameBuffer* buffer, RendererDrawItems* items,
                             RendererLights* lights, int32_t viewport, RendererTargets* targets,
                             int32_t worker)
    : buffer(buffer), drawItems(items), lights(lights), viewport(viewport), targets(targets)
{
    context = targets ? g_workerContexts[worker] : nullptr;
    if (targets)
    {
        auto* const user = static_cast<RenderMemoryPoolUser*>(Mem_Alloc(sizeof(RenderMemoryPoolUser)));
        if (user)
        {
            user->pool = g_workerPools[worker];
            user->bytesUsed = 0;
        }
        poolUser = user;
        auto** const slot = static_cast<RenderCommandBuffer**>(Mem_Alloc(sizeof(RenderCommandBuffer*)));
        auto* const commands = static_cast<RenderCommandBuffer*>(XMemAlloc(sizeof(RenderCommandBuffer), 0x64800000));
        if (commands)
        {
            commands->poolUser = user;
            commands->magic = 0x500009;
            commands->allocateSegment = RenderCommandBuffer_AllocateSegment;
            commands->references = 1;
            commands->unk14 = 0xFFFF0000;
            commands->releaseSegments = RenderCommandBuffer_ReleaseSegments;
            commands->measurePool = RenderCommandBuffer_MeasurePool;
            commands->unkA8 = 0x2000;
        }
        *slot = commands;
        this->commands = slot;
    }
    else
    {
        poolUser = nullptr;
        this->commands = nullptr;
    }
    this->worker = worker;
}

// 0x8237CE10
RendererPass::~RendererPass()
{
    if (commands)
    {
        D3DResource_Release(*commands);
        Mem_Free(commands);
        commands = nullptr;
    }
    if (poolUser)
    {
        RenderMemoryPoolUser_ReturnSegments(poolUser);
        Mem_Free(poolUser);
        poolUser = nullptr;
    }
}

// 0x823A8798
void RenderCommandBuffer_BeginOnScreen(RenderCommandBuffer* const* commands, D3DDevice* device, int32_t untiled, int32_t tiled)
{
    const uint64_t tags[5] = {~0ull, ~0ull, 0, 0, 0};
    if (!untiled)
    {
        const auto tiles = static_cast<int32_t>(Display_GetTileCount());
        if (tiles > 1)
        {
            uint32_t flags = 16;
            uint32_t count = 0;
            if (tiled)
            {
                flags = 17;
                count = static_cast<uint32_t>(tiles);
            }
            D3DDevice_BeginCommandBuffer(device, *commands, flags, tags, tiled ? g_screenTiles : nullptr, count);
            D3DDevice_SetRenderTarget(device, 0, g_tileColourTarget);
            D3DDevice_SetDepthStencilSurface(device, g_tileDepthTarget);
            return;
        }
    }
    D3DDevice_BeginCommandBuffer(device, *commands, 16, tags, nullptr, 0);
    D3DDevice_SetRenderTarget(device, 0, g_screenColourTarget);
    D3DDevice_SetDepthStencilSurface(device, g_screenDepthTarget);
}

// 0x823A8910
void RenderCommandBuffer_End(RenderCommandBuffer* const* commands, D3DDevice* device)
{
    Device_UnbindTextures(device);
    if (D3DDevice_EndCommandBuffer(device) >= 0)
        return;
    const uint64_t tags[5] = {};
    D3DDevice_BeginCommandBuffer(device, *commands, 16, tags, nullptr, 0);
    D3DDevice_EndCommandBuffer(device);
}

void* EmptyTask::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void EmptyTask::operator delete(void* block)
{
    Mem_Free(block);
}

void* AwaitWorkerTask::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void AwaitWorkerTask::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x8237CBC8
void AwaitWorkerTask::Run()
{
    WorkerTask_Wait(awaitedTask);
}

void* RendererStatsTask::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void RendererStatsTask::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x8237CA50
void RendererStatsTask::Run()
{
    DrawContext* const context = g_workerContexts[worker];
    RendererWorkerStats& stats = buffer->workerStats[worker];
    stats.indicesDrawn += context->indicesDrawn;
    stats.drawCalls += context->drawCallCount;
    context->indicesDrawn = 0;
    context->drawCallCount = 0;
    const RenderMemoryPool* const pool = g_workerPools[worker];
    stats.poolBytesUsed = static_cast<uint32_t>(pool->bytesUsed);
    stats.poolBytesTotal = static_cast<uint32_t>(pool->bytesTotal);
}

void* RendererPass::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void RendererPass::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x823742D0. viewLightDirection is the first vector turned by the context's view.
void DrawContext_SetLights(DrawContext* context, const Vec4& direction, const Vec4& lightColour, const Vec4& secondLightDirection, const Vec4& secondLightColour,
                   const Vec4& ambientColour)
{
    context->lightDirection = direction;
    context->lightColour = lightColour;
    context->secondLightDirection = secondLightDirection;
    context->secondLightColour = secondLightColour;
    context->ambientColour = ambientColour;
    context->viewLightDirection = Vec3_TransformNormal(direction, context->view);
}

// 0x82C4EA28. The plane's distance to the point.
float Plane_GetDistanceToPoint(const float* plane, const Vec4* point)
{
    return plane[0] * point->x + (plane[2] * point->z + plane[1] * point->y) - plane[3];
}

// 0x82A03C98. The search starts at *plane and wraps; the Xbox also keeps each distance in a stack array nothing reads.
int32_t Frustum_ClassifySphere(const Frustum* frustum, const Vec4* centre, float radius,
                                                  uint8_t* plane)
{
    uint8_t index = *plane;
    int32_t result = 2;
    for (uint8_t tested = 0; tested < 6; ++tested)
    {
        const float distance = Plane_GetDistanceToPoint(frustum->planes[index], centre);
        if (distance > -radius)
        {
            result = 1;
            if (distance > radius)
            {
                *plane = index;
                return 0;
            }
        }
        index = index + 1 <= 5 ? static_cast<uint8_t>(index + 1) : 0;
    }
    return result;
}

namespace
{
// depthStencil bit 1 follows depthEnabled while depthStencilSurface is set.
void SetDepthTest(D3DDevice* device, uint32_t value)
{
    device->depthEnabled = value;
    device->depthStencil = (device->depthStencil & ~2u) | (((device->depthStencilSurface ? value : 0) & 1) << 1);
    device->dirtyStates |= 0x20800;
}

// depthStencil bit 0 follows stencilEnabled while depthStencilSurface is set.
void SetStencilTest(D3DDevice* device, uint32_t value)
{
    device->stencilEnabled = value;
    device->depthStencil = (device->depthStencil & ~1u) | ((device->depthStencilSurface ? value : 0) & 1);
    device->dirtyStates |= 0x20800;
}

// colourWriteMasks's low four bits follow colourWriteMask while renderTarget is set.
void SetColourWriteEnable(D3DDevice* device, uint32_t value)
{
    device->colourWriteMask = value;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | ((device->renderTarget ? value : 0) & 0xF);
    device->dirtyStates |= 1ull << 37;
}

// The Xbox writes one byte of stencilMasks, counted from the high end, then dirties it.
void SetStencilByte(D3DDevice* device, uint32_t index, uint8_t value)
{
    const uint32_t shift = (3 - index) * 8;
    device->stencilMasks = (device->stencilMasks & ~(0xFFu << shift)) | (static_cast<uint32_t>(value) << shift);
    device->dirtyStates |= 0x10000000;
}

// Before a worker's first stencil bit: the test goes on, its field at bit 14 set to 2 and the one at 8 to 7.
void BeginStencilBits(D3DDevice* device, int32_t worker)
{
    if (g_setStencilBits[worker] || g_maskedStencilBits[worker])
        return;
    device->depthStencil = (device->depthStencil & ~0x1C000u) | 0x8000u;
    device->dirtyStates |= 0x800;
    device->depthStencil |= 0x700;
    device->dirtyStates |= 0x800;
    SetStencilTest(device, 1);
}

// Once a worker has no stencil bits left, or on a reset, the test goes off: byte 3 back to 0, byte 1 to 0xFF.
void EndStencilBits(D3DDevice* device)
{
    device->depthStencil &= ~0x1C000u;
    device->dirtyStates |= 0x800;
    device->depthStencil &= ~0x700u;
    device->dirtyStates |= 0x800;
    SetStencilByte(device, 3, 0);
    SetStencilByte(device, 1, 0xFF);
    SetStencilTest(device, 0);
}
} // namespace

uint32_t g_maskedStencilBits[2]; // 0x82E100F0
uint32_t g_setStencilBits[2];    // 0x82E10168

// 0x8249FE70
void StencilBits_BeginSetting(D3DDevice* device, uint32_t bits, int32_t worker)
{
    BeginStencilBits(device, worker);
    g_setStencilBits[worker] |= bits;
    SetStencilByte(device, 3, static_cast<uint8_t>(g_setStencilBits[worker]));
    SetStencilByte(device, 1, static_cast<uint8_t>(g_maskedStencilBits[worker] | g_setStencilBits[worker]));
}

// 0x8249FF38
void StencilBits_EndSetting(D3DDevice* device, uint32_t bits, int32_t worker)
{
    g_setStencilBits[worker] &= ~bits;
    if (!g_setStencilBits[worker] && !g_maskedStencilBits[worker])
    {
        EndStencilBits(device);
        return;
    }
    SetStencilByte(device, 3, static_cast<uint8_t>(g_setStencilBits[worker]));
    SetStencilByte(device, 1, static_cast<uint8_t>(g_maskedStencilBits[worker] | g_setStencilBits[worker]));
}

// 0x824A0010
void StencilBits_BeginClearing(D3DDevice* device, uint32_t bits, int32_t worker)
{
    BeginStencilBits(device, worker);
    g_maskedStencilBits[worker] |= bits;
    SetStencilByte(device, 1, static_cast<uint8_t>(g_maskedStencilBits[worker] | g_setStencilBits[worker]));
}

// 0x824A00C8
void StencilBits_EndClearing(D3DDevice* device, uint32_t bits, int32_t worker)
{
    g_maskedStencilBits[worker] &= ~bits;
    if (!g_setStencilBits[worker] && !g_maskedStencilBits[worker])
    {
        EndStencilBits(device);
        return;
    }
    SetStencilByte(device, 1, static_cast<uint8_t>(g_maskedStencilBits[worker] | g_setStencilBits[worker]));
}

// 0x824A0190. Clears the worker's bits and turns the test off, leaving all bits writable.
void StencilBits_Reset(D3DDevice* device, int32_t worker)
{
    g_maskedStencilBits[worker] = 0;
    g_setStencilBits[worker] = 0;
    EndStencilBits(device);
}

namespace
{
uint64_t SamplerBit(uint32_t sampler)
{
    return (1ull << 63) >> (sampler + 32);
}

// Sets one 3-bit field of the sampler's fetch word 0 and dirties the sampler.
void SetFetchField(D3DDevice* device, uint32_t sampler, uint32_t shift, uint32_t value)
{
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~(7u << shift)) | ((value & 7) << shift);
    device->dirtyFetchConstants |= SamplerBit(sampler);
}

// A shader constant written in place; the caller dirties it.
void Put(float (&reg)[4], const Vec4& value)
{
    reg[0] = value.x;
    reg[1] = value.y;
    reg[2] = value.z;
    reg[3] = value.w;
}

// The 0x30 flag of the object for the viewport, 0x34 for the second.
int32_t& Shown(WorldObject* object, int32_t viewport)
{
    return viewport ? object->isShownSecond : object->isShown;
}

// The scene message the passes hand the draw code. The Xbox stores v75 as color, which nothing in the passes sets;
// the port puts the ones the other messages carry.
RenderFrameMessage PassMessage(DrawContext* context, int32_t mode, const RendererFrameBuffer* buffer,
                               int32_t viewport)
{
    RenderFrameMessage message{};
    message.drawContext = context;
    message.drawMode = mode;
    message.boneSlot = static_cast<uint32_t>(buffer->boneSlot);
    message.viewport = static_cast<uint32_t>(viewport);
    message.color = Vec4{1.0f, 1.0f, 1.0f, 1.0f};
    message.skipsAttachments = 1;
    message.tintPulse = 0.0f;
    message.drawFlags = 0;
    return message;
}

// The view's matrices, lights and distances into the worker's draw context.
void SetUpContext(DrawContext* context, const RendererFrameBuffer* buffer, int32_t viewport, const Matrix44& view,
                  const Matrix44& projection)
{
    DrawContext_SetView(context, &view);
    DrawContext_SetProjection(context, &projection);
    DrawContext_SetLights(context, buffer->lightDirection, buffer->lightColour, buffer->secondLightDirection, buffer->secondLightColour, buffer->ambientColour);
    const RendererViewFrame& frame = buffer->views[viewport];
    context->nearPlane = frame.nearPlane;
    context->farPlane = frame.farPlane;
    context->aspect = frame.aspect;
    context->fieldOfView = frame.fieldOfView;
}

// The shadow balls: a cube each, its pixels tested against the first cascade. Vtable 0x8211E67C.
class ShadowBallPass : public RendererPass
{
public:
    ShadowBallPass(RendererFrameBuffer* buffer, RendererDrawItems* items, RendererLights* lights,
                  int32_t viewport, RendererTargets* targets, RendererShadowBalls* balls);
    ~ShadowBallPass() override; // 0x8237D338, the deleting form of 0x8237D390
    void Run() override;        // 0x8237D7D8

    RendererShadowBalls* balls;   // 0x50
    D3DIndexBuffer indexBuffer;   // 0x54, the cube's 24 indices, four a face
    uint16_t* indices;            // 0x74, their memory
    D3DVertexBuffer vertexBuffer; // 0x78, the cube's eight corners
    float* vertices;              // 0x98, their memory
};

// The water's surface simulation, for the first viewport. Vtable 0x8211E684.
class WaterSurfacePass : public RendererPass
{
public:
    using RendererPass::RendererPass;
    ~WaterSurfacePass() override = default; // 0x8237DD20, the deleting form
    void Run() override;                    // 0x8237DD78
};

// A pass that draws the world: the objects, the clouds and the rest. Vtables 0x8211E68C, 0x8211E694, 0x8211E6A4,
// 0x8211E6AC, 0x8211E6B4, 0x8211E6BC and 0x8211E6F4 add only the world.
class WorldPass : public RendererPass
{
public:
    WorldPass(RendererFrameBuffer* buffer, RendererDrawItems* items, RendererLights* lights,
              int32_t viewport, RendererTargets* targets, GameWorld* world)
        : RendererPass(buffer, items, lights, viewport, targets, 0), world(world)
    {
    }

    GameWorld* world; // 0x50, the world
};

// The world's objects. Vtable 0x8211E68C.
class WorldObjectsPass : public WorldPass
{
public:
    using WorldPass::WorldPass;
    ~WorldObjectsPass() override = default; // 0x8237DE88, the deleting form
    void Run() override;                    // 0x8237DEE0
};

// Vtable 0x8211E694.
class WorldPatchesPass : public WorldPass
{
public:
    using WorldPass::WorldPass;
    ~WorldPatchesPass() override = default; // 0x8237E1F8, the deleting form
    void Run() override;                    // 0x8237E250
};

// The volume clouds. Vtable 0x8211E6A4.
class VolumeCloudsPass : public WorldPass
{
public:
    using WorldPass::WorldPass;
    ~VolumeCloudsPass() override = default; // 0x8237E8D0, the deleting form
    void Run() override;                    // 0x8237E928
};

// Vtable 0x8211E6AC.
class FirstObjectGroupPass : public WorldPass
{
public:
    using WorldPass::WorldPass;
    ~FirstObjectGroupPass() override = default; // 0x8237E998, the deleting form
    void Run() override;                        // 0x8237E9F0
};

// Vtable 0x8211E6B4.
class BloomObjectGroupPass : public WorldPass
{
public:
    using WorldPass::WorldPass;
    ~BloomObjectGroupPass() override = default; // 0x8237ED68, the deleting form
    void Run() override;                        // 0x8237EDC0
};

// Vtable 0x8211E6BC.
class ThirdObjectGroupPass : public WorldPass
{
public:
    using WorldPass::WorldPass;
    ~ThirdObjectGroupPass() override = default; // 0x8237F000, the deleting form
    void Run() override;                        // 0x8237F058
};

// Vtable 0x8211E6F4.
class SecondObjectGroupPass : public WorldPass
{
public:
    using WorldPass::WorldPass;
    ~SecondObjectGroupPass() override = default; // 0x82380F60, the deleting form
    void Run() override;                         // 0x82380FB8
};

// One slice of the view's draw items, recorded by the second worker. Vtable 0x8211E69C.
class ViewItemsPass : public RendererPass
{
public:
    ViewItemsPass(RendererFrameBuffer* buffer, RendererDrawItems* items, RendererLights* lights,
                  int32_t viewport, RendererTargets* targets, int32_t slice)
        : RendererPass(buffer, items, lights, viewport, targets, 1), viewSlice(slice)
    {
    }
    ~ViewItemsPass() override = default; // 0x8237E468, the deleting form
    void Run() override;                 // 0x8237E4C0

    int32_t viewSlice; // 0x50, 0 behind biasedPlane, 1 in front of it, 2 across it
};

// Sorts and culls the viewport's draw items; it records nothing. Vtable 0x8211E6C4.
class DrawItemSortPass : public RendererPass
{
public:
    DrawItemSortPass(RendererFrameBuffer* buffer, RendererDrawItems* items, RendererLights* lights,
                  int32_t viewport, RenderSpatial* spatial, RendererShadowBalls* balls)
        : RendererPass(buffer, items, lights, viewport, nullptr, 0), spatial(spatial), shadowBalls(balls)
    {
    }
    ~DrawItemSortPass() override = default; // 0x8237F290, the deleting form
    void Run() override;                    // 0x8237F2E8

    RenderSpatial* spatial;           // 0x50, the renderer's spatials entry for the viewport
    RendererShadowBalls* shadowBalls; // 0x54, the shadow balls
};

// Vtable 0x8211E6CC.
class ReflectionPass : public RendererPass
{
public:
    ReflectionPass(RendererFrameBuffer* buffer, RendererDrawItems* items, RendererLights* lights,
                  int32_t viewport, RendererTargets* targets)
        : RendererPass(buffer, items, lights, viewport, targets, 0)
    {
    }
    ~ReflectionPass() override = default; // 0x8237F9B0, the deleting form
    void Run() override;                  // 0x8237FA08

    Vec4 mirrorPoint{}; // 0x50, the buffer's mirrorPoints entry for the viewport; its y is the mirror's height
};

// One of two passes picked by cascade. Vtable 0x8211E6D4.
class ShadowMapPass : public RendererPass
{
public:
    ShadowMapPass(RendererFrameBuffer* buffer, RendererDrawItems* items, RendererLights* lights,
                  int32_t viewport, RendererTargets* targets, int32_t index)
        : RendererPass(buffer, items, lights, viewport, targets, 0), cascade(index)
    {
    }
    ~ShadowMapPass() override = default; // 0x82380080, the deleting form
    void Run() override;                 // 0x823800D8

    int32_t cascade; // 0x50
};

// Vtable 0x8211E6DC; it gets no lights.
class SkyModelsPass : public RendererPass
{
public:
    using RendererPass::RendererPass;
    ~SkyModelsPass() override = default; // 0x823804F0, the deleting form
    void Run() override;                 // 0x82380548
};

// Vtable 0x8211E6E4.
class ShadowTilePass : public RendererPass
{
public:
    using RendererPass::RendererPass;
    ~ShadowTilePass() override = default; // 0x823807C0, the deleting form
    void Run() override;                  // 0x82380818
};

// Vtable 0x8211E6EC.
class BackToFrontItemsPass : public RendererPass
{
public:
    using RendererPass::RendererPass;
    ~BackToFrontItemsPass() override = default; // 0x82380BC0, the deleting form
    void Run() override;                        // 0x82380C18
};

// unk_82DA28D0 and unk_82DA2930: the shadow ball cube's corners and its faces as quads.
constexpr float kCubeCorners[8][3] = {{-1.0f, -1.0f, 1.0f}, {1.0f, -1.0f, 1.0f},  {1.0f, -1.0f, -1.0f},
                                      {-1.0f, -1.0f, -1.0f}, {-1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f},
                                      {1.0f, 1.0f, -1.0f},  {-1.0f, 1.0f, -1.0f}};
constexpr uint16_t kCubeQuads[24] = {0, 1, 5, 4, 1, 2, 6, 5, 3, 0, 4, 7, 2, 3, 7, 6, 4, 5, 6, 7, 0, 3, 2, 1};

ShadowBallPass::ShadowBallPass(RendererFrameBuffer* buffer, RendererDrawItems* items,
                             RendererLights* lights, int32_t viewport, RendererTargets* targets,
                             RendererShadowBalls* balls)
    : RendererPass(buffer, items, lights, viewport, targets, 0), balls(balls)
{
    constexpr uint32_t kProtectWriteCombine = 0x404;
    vertices = static_cast<float*>(XMem_AllocPhysical(sizeof(kCubeCorners), 4, kProtectWriteCombine));
    std::memcpy(vertices, kCubeCorners, sizeof(kCubeCorners));
    XGSetVertexBufferHeader(sizeof(kCubeCorners), 0, 0, 0, &vertexBuffer);
    XGOffsetResourceAddress(&vertexBuffer, vertices);
    indices = static_cast<uint16_t*>(XMem_AllocPhysical(sizeof(kCubeQuads), 4, kProtectWriteCombine));
    std::memcpy(indices, kCubeQuads, sizeof(kCubeQuads));
    XGSetIndexBufferHeader(sizeof(kCubeQuads), 0, kD3dIndex16, 0, 0, &indexBuffer);
    XGOffsetResourceAddress(&indexBuffer, indices);
}

// 0x8237D390
ShadowBallPass::~ShadowBallPass()
{
    platform::PhysicalFree(indices);
    platform::PhysicalFree(vertices);
}

// 0x8237D3E0. Draws the viewport's shadow balls; pixel constants 4 to 7 take a point from view space through the
// first cascade's view and projection.
void ShadowBallPass_DrawBalls(ShadowBallPass* pass)
{
    const int32_t viewport = pass->viewport;
    RendererFrameBuffer* const buffer = pass->buffer;
    D3DDevice* const device = pass->context->device;
    const ShadowCascade& cascade = buffer->cascades[viewport][0];
    const Matrix44 inverse = Matrix_Inverse(buffer->views[viewport].view);
    const Matrix44 toLight =
        Matrix44_Transpose(Matrix44_Multiply(Matrix44_Multiply(inverse, cascade.view), cascade.projection));
    D3DDevice_SetPixelShaderConstantF(device, 4, &toLight.r[0].x, 4, 1ull << 62);
    D3DDevice_SetStreamSource(device, 0, &pass->vertexBuffer, 0, 12, 1);
    D3DDevice_SetIndices(device, &pass->indexBuffer);
    const RendererShadowBalls* const balls = pass->balls;
    const int32_t count = balls->ballCounts[viewport];
    for (int32_t i = 0; i < count; ++i)
    {
        const RenderShadowBall& ball = balls->balls[viewport][i];
        D3DDevice_SetVertexShaderConstantF(device, 0, &ball.worldViewProjTransposed.r[0].x, 4, 1ull << 63);
        D3DDevice_SetVertexShaderConstantF(device, 4, &ball.worldViewTransposed.r[0].x, 4, 1ull << 62);
        Put(device->pixelConstant8, ball.firstPixelShares);
        device->dirtyPixelConstants |= 1ull << 61;
        Put(device->pixelConstant9, ball.secondPixelShares);
        device->dirtyPixelConstants |= 1ull << 61;
        Put(device->pixelConstant2, ball.viewCentre);
        device->dirtyPixelConstants |= 1ull << 63;
        Put(device->pixelConstant3, Vec4{ball.radiusOverFade, 0.0f, 0.0f, 0.0f});
        device->dirtyPixelConstants |= 1ull << 63;
        D3DDevice_DrawIndexedVertices(device, 13, 0, 0, 24);
    }
}

// 0x8237D7D8. Pixel constant 0 moves the pixel position to the viewport's. The Xbox draws the balls twice, adding the
// second screen tile's top for that one; here pixel positions are the whole screen's already.
void ShadowBallPass::Run()
{
    const int32_t viewport = this->viewport;
    const RendererViewFrame& frame = buffer->views[viewport];
    D3DDevice* const device = context->device;
    const Matrix44 projection = frame.projection;
    RenderCommandBuffer_BeginOnScreen(commands, device, 0, 1);
    PictureMotion_SetView(device, buffer, viewport);
    D3DDevice_SetViewport(device, &frame.viewport);
    SetDepthTest(device, 1);
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSrcBlend(device, 8);
    D3DDevice_SetDestBlend(device, 0);
    device->vertexDeclaration = g_positionDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, g_vertexShaders[32]); // "positionviewpos"
    SetColourWriteEnable(device, 7);
    SetStencilTest(device, 1);
    SetStencilByte(device, 2, 0x42);
    SetStencilByte(device, 3, 2);
    device->depthStencil &= ~0x3800u;
    device->dirtyStates |= 0x20800;
    device->depthStencil = (device->depthStencil & ~0x700u) | 0x200u;
    device->dirtyStates |= 0x800;
    device->depthStencil &= ~0x1C000u;
    device->dirtyStates |= 0x800;
    device->rasterMode = (device->rasterMode & ~7u) | 6u;
    device->dirtyStates |= 0x40;
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x30u;
    device->dirtyStates |= 0x20800;
    D3DDevice_SetPixelShader(device, g_pixelShaders[73]); // "shadowball"
    Put(device->pixelConstant1, Vec4{projection.r[2].z + 1.0f, -projection.r[3].z, -projection.r[2].w, projection.r[3].w});
    device->dirtyPixelConstants |= 1ull << 63;

    D3DDevice_SetTexture(device, 0, PostProcess_GetViewportDepth(), SamplerBit(0));
    D3DDevice_SetSamplerMinFilter(device, 0, 0);
    D3DDevice_SetSamplerMagFilter(device, 0, 0);
    SetFetchField(device, 0, 10, 2);
    SetFetchField(device, 0, 13, 2);
    D3DDevice_SetTexture(device, 1, targets->shadowTextures[viewport][0], SamplerBit(1));
    device->fetchConstants[1][5] &= ~3u;
    device->dirtyFetchConstants |= SamplerBit(1);
    D3DDevice_SetSamplerMinFilter(device, 1, 0);
    D3DDevice_SetSamplerMagFilter(device, 1, 0);
    SetFetchField(device, 1, 10, 6);
    SetFetchField(device, 1, 13, 6);

    const D3DViewport& view = frame.viewport;
    const float top = -static_cast<float>(view.y);
    const float left = viewport == 1 ? -static_cast<float>(view.x) : 0.0f;
    Put(device->pixelConstant0, Vec4{top, 0.0f, 0.0f, left});
    device->dirtyPixelConstants |= 1ull << 63;
    ShadowBallPass_DrawBalls(this);

    SetStencilTest(device, 0);
    D3DDevice_SetAlphaBlendEnable(device, 0);
    SetColourWriteEnable(device, 15);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    RenderCommandBuffer_End(commands, device);
}

// 0x8237DD78. The Xbox dereferences the water's world without a null check.
void WaterSurfacePass::Run()
{
    D3DDevice* const device = context->device;
    RenderCommandBuffer_BeginOnScreen(commands, device, 0, 0);
    LevelWater* const water = buffer->world->water;
    if (this->viewport == 0 && water->bodyCount > 0)
    {
        const int32_t viewport = this->viewport;
        const float radius = buffer->players[viewport].radius;
        GameWorld* const world = water->world;
        if (world->state == 1 && water->bodyCount > 0)
        {
            const float time = world->clock.stopTime <= 0.0f ? world->clock.timeScale * g_frameTime : 0.0f;
            for (LevelWaterBody* body : water->bodies)
            {
                if (body)
                    LevelWaterBody_StepLevelsAndCurrent(body, time);
            }
            LevelWaterSurfaceSim_Step(water->surfaceSim, device, time, radius, water, &buffer->players[viewport]);
        }
    }
    RenderCommandBuffer_End(commands, device);
}

// 0x8237DEE0. Marks the world's objects shown in the viewport by its frustum and their draw distance, then calls
// PrepareDraw on each shown one stepped for the buffer's index.
void WorldObjectsPass::Run()
{
    const int32_t viewport = this->viewport;
    const RendererViewFrame& frame = buffer->views[viewport];
    const Matrix44 view = frame.view;
    const Matrix44 projection = frame.projection;
    D3DDevice* const device = context->device;
    const Vec4 eye = frame.eye;
    WorldObjects* const objects = world->objectHolder->objects;
    for (WorldLink& bucket : objects->buckets)
    {
        for (WorldLink* link = bucket.next; link; link = link->next)
        {
            WorldObject* const object = WorldObject::FromLink(link);
            if (object->flags & 4)
                continue;
            int32_t& shown = Shown(object, viewport);
            shown = 1;
            if (!(object->flags & 1))
            {
                uint8_t plane = 0;
                shown = Frustum_ClassifySphere(&frame.frustum, &object->center, object->radius,
                                                                  &plane) != 0;
            }
            if (shown && !(object->flags & 2))
            {
                const Vec4 d{object->center.x - eye.x, object->center.y - eye.y, object->center.z - eye.z, 0.0f};
                shown = d.x * d.x + d.y * d.y + d.z * d.z < object->drawDistance * object->drawDistance;
            }
        }
    }

    const RenderFrameMessage message = PassMessage(context, 4, buffer, viewport);
    SetUpContext(context, buffer, viewport, view, projection);
    RenderCommandBuffer_BeginOnScreen(commands, device, 1, 1);
    D3DDevice_SetViewport(device, &frame.viewport);
    const int32_t index = buffer->drawListIndex;
    for (WorldLink& bucket : objects->buckets)
    {
        for (WorldLink* link = bucket.next; link; link = link->next)
        {
            WorldObject* const object = WorldObject::FromLink(link);
            if (Shown(object, viewport) && object->isStepped[index])
                object->PrepareDraw(&message, index);
        }
    }
    RenderCommandBuffer_End(commands, device);
}

// 0x8237E928. For the first viewport only; the clouds record into the command buffer themselves.
void VolumeCloudsPass::Run()
{
    const int32_t viewport = this->viewport;
    const RendererViewFrame& frame = buffer->views[viewport];
    const Matrix44 view = frame.view;
    const Matrix44 projection = frame.projection;
    if (viewport == 0)
        VolumeClouds_UpdateAndRender(context->device, world, &view, &projection);
}

// Draws one group of the world's object buckets with depth tested, not written, at less or equal.
void DrawObjectGroup(RendererPass* pass, GameWorld* world, int32_t group, int32_t untiled, bool fadePoint)
{
    const int32_t viewport = pass->viewport;
    const RendererFrameBuffer* const buffer = pass->buffer;
    const RendererViewFrame& frame = buffer->views[viewport];
    const Matrix44 view = frame.view;
    const Matrix44 projection = frame.projection;
    DrawContext* const context = pass->context;
    D3DDevice* const device = context->device;
    const RenderFrameMessage message = PassMessage(context, 4, buffer, viewport);
    SetUpContext(context, buffer, viewport, view, projection);
    if (fadePoint)
        context->fadePoint = buffer->players[viewport].point;
    RenderCommandBuffer_BeginOnScreen(pass->commands, device, untiled, 1);
    PictureMotion_SetView(device, buffer, viewport);
    D3DDevice_SetViewport(device, &frame.viewport);
    SetDepthTest(device, 1);
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x60u;
    device->dirtyStates |= 0x20800;
    WorldObjectHolder_DrawGroup(world->objectHolder, group, &message, buffer->drawListIndex, &frame.viewport);
    RenderCommandBuffer_End(pass->commands, device);
}

// 0x8237EDC0. The bloom over the scene copy, when it's on, then draw group 3 with no depth test or write.
void BloomObjectGroupPass::Run()
{
    const int32_t viewport = this->viewport;
    const RendererFrameBuffer* const buffer = this->buffer;
    const RendererViewFrame& frame = buffer->views[viewport];
    const Matrix44 view = frame.view;
    const Matrix44 projection = frame.projection;
    DrawContext* const context = this->context;
    D3DDevice* const device = context->device;
    const RenderFrameMessage message = PassMessage(context, 4, buffer, viewport);
    SetUpContext(context, buffer, viewport, view, projection);
    RenderCommandBuffer_BeginOnScreen(commands, device, 1, 1);
    PictureMotion_SetView(device, buffer, viewport);
    D3DDevice_SetViewport(device, &frame.viewport);
    SetDepthTest(device, 0);
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    // The Xbox falls back to g_fullScreenCopy for a null viewport, which this one never is.
    if (g_drawsBloom)
        PostProcess_DrawBloom(&message, PostProcess_GetViewportCopy(&frame.viewport), buffer->bloomSettings[0], buffer->bloomSettings[1],
                                buffer->bloomSettings[2] * g_graphicsQuality.bloom, buffer->bloomSettings[3], buffer->bloomSettings[4], buffer->bloomTint);
    WorldObjectHolder_DrawGroup(world->objectHolder, 3, &message, buffer->drawListIndex, &frame.viewport);
    RenderCommandBuffer_End(commands, device);
}

// 0x8237D080. Stencil bit 4 for entry flag 0x800, 128 for 0x8000 and 2 without 0x80000, each set or else cleared.
void RendererPass_BeginEntryStencil(RendererPass* pass, const WorldDrawEntry* entry)
{
    D3DDevice* const device = pass->context->device;
    const uint32_t flags = entry->flags[pass->viewport];
    const auto mark = [&](bool set, uint32_t bits) {
        if (set)
            StencilBits_BeginSetting(device, bits, pass->worker);
        else
            StencilBits_BeginClearing(device, bits, pass->worker);
    };
    mark(flags & 0x800, 4);
    mark(flags & 0x8000, 128);
    mark(!(flags & 0x80000), 2);
}

// 0x8237D268. Takes the bits 8237D080 marked off again.
void RendererPass_EndEntryStencil(RendererPass* pass, const WorldDrawEntry* entry)
{
    D3DDevice* const device = pass->context->device;
    const uint32_t flags = entry->flags[pass->viewport];
    const auto unmark = [&](bool set, uint32_t bits) {
        if (set)
            StencilBits_EndSetting(device, bits, pass->worker);
        else
            StencilBits_EndClearing(device, bits, pass->worker);
    };
    unmark(flags & 0x800, 4);
    unmark(flags & 0x8000, 128);
    unmark(!(flags & 0x80000), 2);
}

// 0x8237D1B8. Draws the entry tinted by its colour; flag 0x2000 draws it with D3DDevice_SetDepthBias's 0.001 on.
void WorldDrawEntry_Draw(WorldDrawEntry* entry, const RenderFrameMessage* message)
{
    D3DDevice* const device = message->drawContext->device;
    const uint32_t viewport = message->viewport;
    if (entry->flags[viewport] & 0x2000)
        D3DDevice_SetDepthBias(device, 0.001f); // flt_820FEFEC
    ModelInstance_DrawTinted(entry->model, message, entry->frames, reinterpret_cast<const Vec4*>(entry->color),
                           entry->frameCount, (entry->flags[viewport] >> 16) & 1, entry->boxIndex);
    if (entry->flags[viewport] & 0x2000)
        D3DDevice_SetDepthBias(device, 0.0f);
}

// 0x8237D158. 1 when the entry's sphere is wholly in front of the plane, 0 wholly behind, 2 across it. The Xbox
// picks the centre's w from a select mask in v35 and v67, which nothing sets; it means {x, y, z, 1}.
int32_t BoundingSphere_ClassifyPlane(const WorldDrawEntry* entry, const Vec4* plane)
{
    const Vec4& centre = entry->center;
    const float distance = centre.x * plane->x + centre.y * plane->y + centre.z * plane->z + plane->w;
    const float radius = entry->radius;
    if (distance > radius)
        return 1;
    if (distance < -radius)
        return 0;
    return 2;
}

float& Lane(Vec4& vector, int32_t index)
{
    switch (index)
    {
    case 0:
        return vector.x;
    case 1:
        return vector.y;
    case 2:
        return vector.z;
    default:
        return vector.w;
    }
}

// 0x8237CE80. Each cascade's view times projection, start distance, shadow map and world value into the draw
// context; cascade 2's map is g_farShadowMap, and sampler 12 gets the rotation noise.
void RendererPass_SetShadowCascades(RendererPass* pass)
{
    DrawContext* const context = pass->context;
    const int32_t viewport = pass->viewport;
    for (int32_t i = 0; i < 3; ++i)
    {
        const ShadowCascade& cascade = pass->buffer->cascades[viewport][i];
        context->cascadeMatrices[i] = Matrix44_Multiply(cascade.view, cascade.projection);
        Lane(context->cascadeStarts, i) = cascade.startDistance;
        context->shadowMaps[i] = i == 2 ? g_farShadowMap : pass->targets->shadowTextures[viewport][i];
        Lane(context->shadowConstants, i + 1) = cascade.shadowConstant;
    }
    context->rotationNoise = g_rotationNoiseTexture;
}

// The Xbox's distances here come from a refined reciprocal square root estimate.
float Distance3(const Vec4& a, const Vec4& b)
{
    const float x = a.x - b.x;
    const float y = a.y - b.y;
    const float z = a.z - b.z;
    return std::sqrt(x * x + y * y + z * z);
}

// The float 8 bytes before levelDistances[levelCount], the second last level's start. With under two levels the Xbox
// reads waveFrequency, or itemCount's bits.
float PatchFarLimit(const ScatterPatch& patch)
{
    if (patch.levelCount >= 2)
        return patch.levelDistances[patch.levelCount - 2] * g_graphicsQuality.grassDistance;
    return patch.levelCount == 1 ? std::bit_cast<float>(patch.itemCount) : patch.waveFrequency;
}

// Bits 23 and 24 of the sampler's fetch word 3 to 1.
void SetSamplerMipLinear(D3DDevice* device, uint32_t sampler)
{
    device->fetchConstants[sampler][3] = (device->fetchConstants[sampler][3] & ~0x01800000u) | 0x00800000u;
    device->dirtyFetchConstants |= SamplerBit(sampler);
}

// 0x8238DA78. Pixel constant 70: the point moved half the size along the light's x and z, and 1 / (3 * size).
// Pixel constant 71: the light's yaw as two axes of length sqrt 12, the first stretched by 4 to 1 as its pitch rises.
void ScatterPatches_SetPlayerShadeConstants(D3DDevice* device, const Vec4& point, float size)
{
    constexpr float kSpan = 12.0f;        // flt_820FF0E4
    constexpr float kHalfPi = 1.5707964f; // flt_82109808
    constexpr float kFlat = 4.0f;         // flt_821089D8
    const Vec4 light = g_environmentConstants.lightDirection;
    float pitch;
    float yaw;
    Vector3_ToPitchYaw(&pitch, &yaw, light);
    const float root = std::sqrt(kSpan);
    const float stretch = Math_Remap(pitch, 0.0f, kHalfPi, kFlat, 1.0f);
    const float cosine = Math_PolynomialCos(yaw);
    const float sine = Math_PolynomialSin(yaw);
    const float half = size * 0.5f;
    device->pixelConstant70[0] = light.x * half + point.x;
    device->pixelConstant70[1] = point.y;
    device->pixelConstant70[2] = light.z * half + point.z;
    device->pixelConstant70[3] = 2.0f / (half * kSpan);
    device->dirtyPixelConstants |= 1ull << 46;
    device->pixelConstant71[0] = cosine * stretch * root;
    device->pixelConstant71[1] = -(sine * stretch * root);
    device->pixelConstant71[2] = sine * root;
    device->pixelConstant71[3] = cosine * root;
    device->dirtyPixelConstants |= 1ull << 46;
}

// 0x8238D8C8. Within reach of the eye, flags the patch's items in the frustum: all of them when its box is wholly
// inside, else each by its own box.
void ScatterPatch_FlagItemsInFrustum(ScatterPatch* patch, const Frustum* frustum, const Vec4& eye)
{
    if (Distance3(eye, patch->center) - patch->radius > PatchFarLimit(*patch))
        return;
    if (Frustum_TestBox(frustum, &patch->lowCorner, &patch->highCorner) == 2)
    {
        for (int32_t i = 0; i < patch->itemCount; ++i)
            patch->items[i].flags |= 0x80000000u;
        return;
    }
    for (int32_t i = 0; i < patch->itemCount; ++i)
    {
        ScatterItem& item = patch->items[i];
        const bool inside = Frustum_TestBox(frustum, &item.lowCorner, &item.highCorner) != 0;
        item.flags = (item.flags & 0x7FFFFFFFu) | (inside ? 0x80000000u : 0u);
    }
}

// 0x8238D650. Puts each item at its level for the viewport by its distance from the eye, lowered by half the box's
// height; items out of the frustum go to the last. Past the second last level's start, all go to the last at once.
void ScatterPatch_PickItemLevels(ScatterPatch* patch, int32_t viewport, const Vec4& eye)
{
    ScatterPatchView& view = patch->views[viewport];
    const float distance = Distance3(eye, patch->center);
    if (patch->levelCount < 2)
    {
        view.isFar = 1;
        return;
    }
    const int32_t last = patch->levelCount - 1;
    if (distance - patch->radius > PatchFarLimit(*patch))
    {
        if (view.isFar)
            return;
        for (int32_t i = 0; i < patch->itemCount; ++i)
            patch->items[i].levels[viewport] = last;
        std::memset(view.levelCounts, 0, sizeof(view.levelCounts));
        view.levelCounts[last] = patch->itemCount;
        view.isFar = 1;
        return;
    }
    view.isFar = 0;
    Vec4 from = eye;
    from.y -= (patch->highCorner.y - patch->lowCorner.y) * 0.5f;
    const float stretch = g_graphicsQuality.grassDistance; // port only
    for (int32_t i = 0; i < patch->itemCount; ++i)
    {
        ScatterItem& item = patch->items[i];
        const uint32_t flags = item.flags;
        int32_t level = last;
        if (flags & 0x80000000u)
        {
            const float itemDistance = Distance3(from, item.transform.r[3]);
            for (int32_t j = 0; j < patch->levelCount && !(patch->levelDistances[j] * stretch > itemDistance); ++j)
                level = j;
            const int32_t lowest = static_cast<int32_t>(flags << 2) >> 24;
            if ((flags & 0x40000000u) && level < lowest)
                level = lowest;
        }
        if (item.levels[viewport] != level)
        {
            --view.levelCounts[item.levels[viewport]];
            item.levels[viewport] = level;
            ++view.levelCounts[level];
        }
    }
}

// 0x8238BE48. Draws the world's 0x1080 patches in the frustum, each level but the last up to 300 items at a time
// with samplers 16 and 17 on its textures. The Xbox takes the world's 0x107C.
void ScatterPatches_Draw(const InlineArray& patches, DrawContext* context, const Vec4& point, const Vec4& eye,
                             const Frustum* frustum, int32_t viewport, float size)
{
    constexpr int32_t kBatch = 300;
    constexpr float kLevelScale = 10.0f; // flt_821089C0
    constexpr float kValue = 0.0f;       // flt_82000C20
    if (!patches.count)
        return;
    ScatterPatch* patch = InlineArray_Begin<ScatterPatch>(patches);
    ScatterPatch* const end = InlineArray_End<ScatterPatch>(patches);
    if (patch == end)
        return;

    D3DDevice* const device = context->device;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    D3DDevice_SetSamplerMinFilter(device, 16, 1);
    SetSamplerMipLinear(device, 16);
    SetFetchField(device, 16, 10, 2);
    SetFetchField(device, 16, 13, 2);
    D3DDevice_SetSamplerMinFilter(device, 17, 1);
    D3DDevice_SetSamplerMagFilter(device, 17, 1);
    SetSamplerMipLinear(device, 17);
    SetFetchField(device, 17, 10, 2);
    SetFetchField(device, 17, 13, 2);
    ScatterPatches_SetPlayerShadeConstants(device, point, size);
    D3DTexture* bound = patch->coverageTexture;
    D3DDevice_SetTexture(device, 16, bound, SamplerBit(16));
    D3DDevice_SetTexture(device, 17, patch->heightTexture, SamplerBit(17));
    D3DDevice_SetSamplerMagFilter(device, 16, 1);
    DrawContext_BeginAlphaToMask(context, 0);
    context->filtersAnisotropic = 0;

    // changed starts set, so the per-patch state is always put; flags gains 8 after the first draw and keeps it.
    uint32_t changed = 1;
    uint32_t flags = 16;
    Matrix44 matrices[kBatch];
    for (; patch < end; ++patch)
    {
        changed |= patch->isFirstOfPatch;
        if (!Frustum_TestBox(frustum, &patch->lowCorner, &patch->highCorner))
            continue;
        ScatterPatch_FlagItemsInFrustum(patch, frustum, eye);
        ScatterPatch_PickItemLevels(patch, viewport, eye);
        const ScatterPatchView& view = patch->views[viewport];
        if (view.isFar)
            continue;
        if (changed)
        {
            if (bound != patch->coverageTexture)
            {
                D3DDevice_SetTexture(device, 16, patch->coverageTexture, SamplerBit(16));
                D3DDevice_SetTexture(device, 17, patch->heightTexture, SamplerBit(17));
                bound = patch->coverageTexture;
            }
            if (!patch->coverageAsset)
                D3DDevice_SetSamplerMagFilter(device, 16, 0);
            device->vertexConstant119[0] = patch->uvOffset[0];
            device->vertexConstant119[1] = patch->uvOffset[1];
            device->vertexConstant119[2] = patch->uvScale[0];
            device->vertexConstant119[3] = patch->uvScale[1];
            device->dirtyVertexConstants |= 1ull << 34;
            device->vertexConstant118[0] = patch->heightScale;
            device->vertexConstant118[1] = 0.0f;
            device->vertexConstant118[2] = 0.0f;
            device->vertexConstant118[3] = 0.0f;
            device->dirtyVertexConstants |= 1ull << 34;
            context->animationSpeed = patch->animationSpeed;
            context->swayAmount = patch->waveAmplitude;
            context->waveScale = patch->waveFrequency;
            DrawContext_SetWindConstants(context);
        }
        for (int32_t level = 0; level < patch->levelCount - 1; ++level)
        {
            if (!view.levelCounts[level])
                continue;
            RenderGraphInstance* const graph = patch->model->renderGraph;
            RenderGraphInstance_SelectLods(graph, context->objectBitsSlot, &g_identityMatrix, &g_identityMatrix, kLevelScale,
                                    static_cast<uint32_t>(level), static_cast<uint32_t>(level));
            int32_t next = 0;
            for (int32_t left = view.levelCounts[level]; left > 0;)
            {
                const int32_t count = std::min(left, kBatch);
                for (int32_t k = 0; k < count; ++k)
                {
                    while (patch->items[next].levels[viewport] != level)
                        ++next;
                    matrices[k] = patch->items[next].transform;
                    ++next;
                }
                // The Xbox's colour is v43 | v75, which nothing sets; flags 16 and 24 don't read it.
                DrawContext_DrawGraph(context, patch->model->renderGraph, 4, matrices, count, 0, -1, flags, kValue,
                                       Vec4{});
                left -= count;
                flags |= 8;
            }
        }
    }
    DrawContext_EndAlphaToMask(context);
    context->filtersAnisotropic = 1;
    device->rasterMode = (device->rasterMode & ~7u) | 2;
    device->dirtyStates |= 0x40;
    D3DDevice_SetTexture(device, 16, nullptr, SamplerBit(16));
    D3DDevice_SetTexture(device, 17, nullptr, SamplerBit(17));
}

// 0x8237E250. The world's 0x1080 patches for the view, depth tested and written, with colour writes 0 to 2.
void WorldPatchesPass::Run()
{
    const int32_t viewport = this->viewport;
    const RendererFrameBuffer* const buffer = this->buffer;
    DrawContext* const context = this->context;
    D3DDevice* const device = context->device;
    const RendererViewFrame& frame = buffer->views[viewport];
    const Matrix44 view = frame.view;
    const Matrix44 projection = frame.projection;
    DrawContext_SetView(context, &view);
    DrawContext_SetProjection(context, &projection);
    DrawContext_SetTime(context, buffer->time);
    context->objectBitsSlot = viewport;
    RendererPass_SetShadowCascades(this);
    RenderCommandBuffer_BeginOnScreen(commands, device, 0, 1);
    PictureMotion_SetView(device, buffer, viewport);
    DrawContext_PrepareForMode(&frame.viewport, context, 4);
    D3DDevice_SetViewport(device, &frame.viewport);
    SetDepthTest(device, 1);
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x60u;
    device->dirtyStates |= 0x20800;
    SetColourWriteEnable(device, 7);
    const RendererPlayer& player = buffer->players[viewport];
    ScatterPatches_Draw(buffer->world->scatterPatches, context, player.point, frame.eye, &frame.frustum, viewport,
                            player.radius);
    SetColourWriteEnable(device, 15);
    RenderCommandBuffer_End(commands, device);
}

bool WorldDrawEntry_CastsShadow(const RendererPass* pass, const WorldDrawEntry* entry);

// Port only: goes through an entry's draws just for rays to know of them. The game counts the others to see if there are
// too many.
void NoteUnseenEntry(DrawContext* context, WorldDrawEntry* entry, const RenderFrameMessage* message)
{
    const uint32_t indicesDrawn = context->indicesDrawn;
    const uint32_t drawCallCount = context->drawCallCount;
    const OcclusionView* const occlusion = std::exchange(context->occlusion, nullptr);
    context->occluders = nullptr;
    if (!(entry->color[3] < 1.0f))
        WorldDrawEntry_Draw(entry, message);
    context->occlusion = occlusion;
    context->indicesDrawn = indicesDrawn;
    context->drawCallCount = drawCallCount;
}

// 0x8237E4C0. The view's items, each in its cell's lights: with one camera and the worker's splitsView set, only those
// whose sphere is on the slice's side of biasedPlane. Else slice 2 draws them all and the others record nothing.
void ViewItemsPass::Run()
{
    const int32_t viewport = this->viewport;
    const RendererFrameBuffer* const buffer = this->buffer;
    DrawContext* const context = this->context;
    D3DDevice* const device = context->device;
    const bool split = buffer->cameraCount == 1 && buffer->workerStats[worker].splitsView;
    Occlusion* const occlusion = buffer->world->renderer->occlusion[viewport];
    OccluderDraws* const occluders = occlusion->BeginSlice(viewSlice);
    if (!split && viewSlice != 2)
    {
        const uint64_t tags[5] = {};
        D3DDevice_BeginCommandBuffer(device, *commands, 16, tags, nullptr, 0);
        D3DDevice_EndCommandBuffer(device);
        return;
    }

    const RendererViewFrame& frame = buffer->views[viewport];
    const RenderFrameMessage message = PassMessage(context, 4, buffer, viewport);
    const Matrix44 view = frame.view;
    const Matrix44 projection = viewSlice == 0 ? frame.firstBiasedProjection : viewSlice == 1 ? frame.secondBiasedProjection : frame.projection;
    DrawContext_SetView(context, &view);
    DrawContext_SetProjection(context, &projection);
    DrawContext_SetTime(context, buffer->time);
    context->objectBitsSlot = viewport;
    const RendererPlayer& player = buffer->players[viewport];
    DrawContext_SetPlayerBrush(context, player.point, player.speed, player.rideSize);
    RendererPass_SetShadowCascades(this);
    RenderCommandBuffer_BeginOnScreen(commands, device, 0, viewSlice == 2);
    DrawContext_PrepareForMode(&frame.viewport, context, 4);
    D3DDevice_SetViewport(device, &frame.viewport);
    SetDepthTest(device, 1);
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x60u;
    device->dirtyStates |= 0x20800;
    StencilBits_Reset(device, worker);
    StencilBits_BeginSetting(device, 32, worker);

    bool first = true;
    int32_t lastCell = 0;
    const RendererDrawItems* const items = drawItems;
    EntryMotionSetter motions(device, buffer, items->drawList, viewport,
                              viewSlice == 0   ? PictureProjection::FirstBiased
                              : viewSlice == 1 ? PictureProjection::SecondBiased
                                               : PictureProjection::Whole);
    const OcclusionView occlusionView(*occlusion, frame.projection, projection);
    context->occlusion = &occlusionView;
    for (int32_t i = 0; i < items->itemCounts[viewport]; ++i)
    {
        const RendererDrawItem& item = items->items[viewport][i];
        WorldDrawEntry* const entry = item.entry;
        if (!item.isInView && !item.isForRays)
            continue;
        if (BoundingSphere_ClassifyPlane(entry, &frame.biasedPlane) != viewSlice && split)
            continue;
        if (item.isForRays)
        {
            const bool isCaster = WorldDrawEntry_CastsShadow(this, entry);
            D3DDevice_NoteForRays(device, item.isInView ? render::RayNotes::Drawn : render::RayNotes::Unseen,
                                  render::kRayMaskSolid | (isCaster ? render::kRayMaskCaster : 0));
        }
        else
        {
            D3DDevice_NoteForRays(device, render::RayNotes::None, 0);
        }
        if (!item.isInView)
        {
            NoteUnseenEntry(context, entry, &message);
            continue;
        }
        if (first || item.gridCell != lastCell)
            RendererLights_SetCellConstants(lights, context, 4, item.gridCell);
        lastCell = item.gridCell;
        RendererPass_BeginEntryStencil(this, entry);
        motions.Set(entry);
        const bool isLevels = (entry->flags[viewport] & 0x4000) != 0;
        context->occluders = isLevels && !(entry->color[3] < 1.0f) && motions.IsStill() ? occluders : nullptr;
        if (!(entry->flags[viewport] & 0x20) || !(entry->color[3] < 1.0f))
            WorldDrawEntry_Draw(entry, &message);
        RendererPass_EndEntryStencil(this, entry);
        first = false;
    }
    D3DDevice_NoteForRays(device, render::RayNotes::None, 0);
    context->occluders = nullptr;
    context->occlusion = nullptr;
    StencilBits_EndSetting(device, 32, worker);
    RenderCommandBuffer_End(commands, device);
}

// 0x8237E9F0. Draw group 0 with depth written, then unless online the see-through entries in the view, each in its
// cell's lights, with stencil bit 32 set throughout.
void FirstObjectGroupPass::Run()
{
    const int32_t viewport = this->viewport;
    const RendererFrameBuffer* const buffer = this->buffer;
    const RendererViewFrame& frame = buffer->views[viewport];
    const Matrix44 view = frame.view;
    const Matrix44 projection = frame.projection;
    DrawContext* const context = this->context;
    D3DDevice* const device = context->device;
    const RenderFrameMessage message = PassMessage(context, 4, buffer, viewport);
    const RenderFrameMessage entryMessage = PassMessage(context, 64, buffer, viewport);
    SetUpContext(context, buffer, viewport, view, projection);
    RenderCommandBuffer_BeginOnScreen(commands, device, 0, 1);
    PictureMotion_SetView(device, buffer, viewport);
    D3DDevice_SetViewport(device, &frame.viewport);
    SetDepthTest(device, 1);
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x60u;
    device->dirtyStates |= 0x20800;
    WorldObjectHolder_DrawGroup(world->objectHolder, 0, &message, buffer->drawListIndex, &frame.viewport);
    if (!g_isOnline)
    {
        DrawContext_PrepareForMode(&frame.viewport, context, 8);
        StencilBits_Reset(device, worker);
        StencilBits_BeginSetting(device, 32, worker);
        bool first = true;
        int32_t lastCell = 0;
        const RendererDrawItems* const items = drawItems;
        EntryMotionSetter motions(device, buffer, items->drawList, viewport);
        for (int32_t i = 0; i < items->itemCounts[viewport]; ++i)
        {
            const RendererDrawItem& item = items->items[viewport][i];
            WorldDrawEntry* const entry = item.entry;
            if (!item.isInView || !(entry->flags[viewport] & 0x20) || !(entry->color[3] < 1.0f))
                continue;
            if (first || item.gridCell != lastCell)
                RendererLights_SetCellConstants(lights, context, 6, item.gridCell);
            lastCell = item.gridCell;
            RendererPass_BeginEntryStencil(this, entry);
            motions.Set(entry);
            WorldDrawEntry_Draw(entry, &entryMessage);
            RendererPass_EndEntryStencil(this, entry);
            first = false;
        }
        StencilBits_EndSetting(device, 32, worker);
    }
    RenderCommandBuffer_End(commands, device);
}

// 0x8237F058. Draw group 2, with the player's point for the fades.
void ThirdObjectGroupPass::Run()
{
    DrawObjectGroup(this, world, 2, 1, true);
}

// 0x82380FB8. Draw group 1.
void SecondObjectGroupPass::Run()
{
    DrawObjectGroup(this, world, 1, 0, false);
}

// 0x823A8890. Begins the command buffer and draws into the target and depth surface given.
void RenderCommandBuffer_BeginOnTarget(RenderCommandBuffer* const* commands, D3DDevice* device, D3DSurface* target, D3DSurface* depth)
{
    const uint64_t tags[5] = {~0ull, ~0ull, 0, 0, 0};
    D3DDevice_BeginCommandBuffer(device, *commands, 16, tags, nullptr, 0);
    D3DDevice_SetRenderTarget(device, 0, target);
    D3DDevice_SetDepthStencilSurface(device, depth);
}

// 0x822E5020. Draws the model once, scaled, turned by the angles and moved to the position. The Xbox picks the
// position's w through an uninitialised vector register; taken as zero, so w is the position's plus 1.
void ModelInstance_DrawAt(ModelInstance* model, const RenderFrameMessage* message, const Vec4* position, const float* angles,
                   float scale)
{
    const Matrix44 rotation = Matrix44_RotationQuaternion(Quat_Normalize(Quat_FromEuler(angles)));
    Matrix44 matrix = Matrix44_Multiply(Matrix44_Scaling(scale, scale, scale), rotation);
    matrix.r[3] = Vec4{position->x + matrix.r[3].x, position->y + matrix.r[3].y, position->z + matrix.r[3].z,
                       position->w + matrix.r[3].w};
    ModelInstance_Draw(model, message, &matrix, 1, 0, -1);
}

// 0x8239FD90. Draws the world's skyModels at the camera, or with staysAtOrigin at kSkyOrigin, with stencil bit 1 for
// marksStencil. Port only: buffer has the view's motion, or is null for a view without one.
void SkyModels_Draw(SkyModels* models, const RenderFrameMessage* message, int32_t viewport,
                            D3DDevice* device, int32_t worker, const RendererFrameBuffer* buffer)
{
    static const Vec4 kSkyOrigin = {0.0f, 0.0f, 0.0f, 0.0f}; // 0x82E2B730
    if (!models->models[0].model)
        return;
    for (SkyModel& entry : models->models)
    {
        ModelInstance* const model = entry.model;
        if (!model)
            continue;
        ModelObjectState_UpdateShownObjects(&model->objectState, viewport);
        if (entry.marksStencil)
            StencilBits_BeginSetting(device, 1, worker);
        // Without a camera the Xbox's position is an unset register; zero here.
        Vec4 camera{};
        if (g_currentCamera)
            camera = g_currentCamera->position;
        if (buffer && entry.staysAtOrigin)
            PictureMotion_SetView(device, buffer, viewport);
        else if (buffer)
            PictureMotion_SetAtEye(device, buffer, viewport);
        ModelInstance_DrawAt(model, message, entry.staysAtOrigin ? &kSkyOrigin : &camera, entry.angles, entry.scale);
        if (entry.marksStencil)
            StencilBits_EndSetting(device, 1, worker);
    }
}

// The inlined XMMatrixReflect. The Xbox normalises the plane with a refined reciprocal square root estimate.
Matrix44 Matrix44_Reflect(const Vec4& plane)
{
    const float scale = 1.0f / std::sqrt(plane.x * plane.x + plane.y * plane.y + plane.z * plane.z);
    const Vec4 p{plane.x * scale, plane.y * scale, plane.z * scale, plane.w * scale};
    const Vec4 n{-2.0f * p.x, -2.0f * p.y, -2.0f * p.z, 0.0f};
    return Matrix44{{{p.x * n.x + 1.0f, p.x * n.y, p.x * n.z, 0.0f},
                     {p.y * n.x, p.y * n.y + 1.0f, p.y * n.z, 0.0f},
                     {p.z * n.x, p.z * n.y, p.z * n.z + 1.0f, 0.0f},
                     {p.w * n.x, p.w * n.y, p.w * n.z, 1.0f}}};
}

// 0x8237FA08. The first viewport's scene mirrored in the level of the buffer's mirrorPoints, clipped to above it,
// into g_reflectionTexture for the water; the items and the sky models draw only with one viewport.
void ReflectionPass::Run()
{
    constexpr float kAlphaRef = 128.0f / 255.0f; // flt_820FE47C
    constexpr uint32_t kClearColour = 0xFF405080;
    DrawContext* const context = this->context;
    D3DDevice* const device = context->device;
    if (this->viewport || RayTracing_IsOn(buffer, render::kRaysForWater)) // whose rays draw it later
    {
        RenderCommandBuffer_BeginOnTarget(commands, device, g_reflectionColourTarget, g_reflectionDepthTarget);
        RenderCommandBuffer_End(commands, device);
        return;
    }

    const int32_t viewport = this->viewport;
    const RendererFrameBuffer* const buffer = this->buffer;
    const RendererViewFrame& frame = buffer->views[viewport];
    const RenderFrameMessage message = PassMessage(context, 16, buffer, viewport);
    const Matrix44 view = frame.view;
    const Matrix44 projection = frame.projection;
    DrawContext_SetProjection(context, &projection);
    context->objectBitsSlot = viewport;
    mirrorPoint = buffer->mirrorPoints[viewport];
    const Vec4 plane{0.0f, 1.0f, 0.0f, -mirrorPoint.y};
    const Matrix44 mirrored = Matrix44_Multiply(Matrix44_Reflect(plane), view);
    DrawContext_SetView(context, &mirrored);
    const Matrix44 inverse = Matrix_Inverse(Matrix44_Multiply(mirrored, projection));
    float clip[4];
    for (int i = 0; i < 4; ++i)
        clip[i] = plane.x * inverse.r[i].x + plane.y * inverse.r[i].y + plane.z * inverse.r[i].z +
                  plane.w * inverse.r[i].w;
    RenderCommandBuffer_BeginOnTarget(commands, device, g_reflectionColourTarget, g_reflectionDepthTarget);
    for (D3DTexture*& map : context->shadowMaps)
        map = nullptr;
    DrawContext_PrepareForMode(&frame.viewport, context, 16);
    D3DDevice_SetViewport(device, &frame.viewport);
    SetDepthTest(device, 1);
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x60u;
    // The Xbox's clear stencil is r8, left holding dirtyStates's low word from here.
    const auto stencil = static_cast<uint32_t>(device->dirtyStates);
    device->dirtyStates |= 0x20800;
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = kAlphaRef;
    device->dirtyStates |= 0x8000000;
    device->alphaTest = (device->alphaTest & ~7u) | 4;
    device->dirtyStates |= 0x200;
    D3DDevice_Clear(device, 0, nullptr, 0x11, kClearColour, 0.0f, stencil, false);
    D3DDevice_SetClipPlane(device, 0, clip);
    D3DDevice_SetClipPlaneEnable(device, 1);
    RendererLights_SetCellConstants(lights, context, 0, 0);
    if (buffer->cameraCount == 1)
    {
        const RendererDrawItems* const items = drawItems;
        for (int32_t i = 0; i < items->itemCounts[viewport]; ++i)
        {
            const RendererDrawItem& item = items->items[viewport][i];
            if (item.isInView)
                WorldDrawEntry_Draw(item.entry, &message);
        }
        SkyModels_Draw(buffer->world->skyModels, &message, viewport, device, worker, nullptr);
    }
    D3DDevice_SetClipPlaneEnable(device, 0);
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    D3DDevice_Resolve(device, 0, nullptr, g_reflectionTexture, nullptr, 0, 0, nullptr, 0.0f, 0, nullptr);
    RenderCommandBuffer_End(commands, device);
}

// 0x82380470. Whether the entry casts a shadow: not with flag 0x800, always with 0x4000, else only with one
// viewport, and online only while the multiplayer game isn't over its object limit.
bool WorldDrawEntry_CastsShadow(const RendererPass* pass, const WorldDrawEntry* entry)
{
    const uint32_t flags = entry->flags[pass->viewport];
    if (flags & 0x800)
        return false;
    if (flags & 0x4000)
        return true;
    if (pass->buffer->cameraCount > 1)
        return false;
    if (!g_isOnline)
        return true;
    return !Multiplayer_HasTooManyObjects();
}

// 0x823800D8. Shadow cascade cascade's depth map: the items seen in it that cast shadows, drawn from the light into
// the targets' surface and resolved into its texture.
void ShadowMapPass::Run()
{
    const int32_t viewport = this->viewport;
    const RendererFrameBuffer* const buffer = this->buffer;
    DrawContext* const context = this->context;
    D3DDevice* const device = context->device;
    const RenderFrameMessage message = PassMessage(context, 1, buffer, viewport);
    const ShadowCascade& cascade = buffer->cascades[viewport][this->cascade];
    const Matrix44 view = cascade.view;
    const Matrix44 projection = cascade.projection;
    DrawContext_SetView(context, &view);
    DrawContext_SetProjection(context, &projection);
    context->objectBitsSlot = viewport;
    RendererTargets* const targets = this->targets;
    RenderCommandBuffer_BeginOnTarget(commands, device, nullptr, targets->shadowSurfaces[viewport][this->cascade]);
    D3DDevice_Clear(device, 0, nullptr, 0x10, 0, 1.0f, 0, false);

    // 1024 square for cascade 0 and 768 for 1 with one viewport, 512 with two.
    uint32_t size = 0xFFFFFFFF;
    if (targets->startedCount == 1)
        size = this->cascade ? 0x300 : 0x400;
    else if (targets->startedCount == 2)
        size = 0x200;
    if (size != 0xFFFFFFFF)
        size *= g_shadowScale;
    const D3DViewport port{0, 0, size, size, 0.0f, 1.0f};
    D3DDevice_SetViewport(device, &port);
    D3DDevice_SetPixelShader(device, nullptr);
    SetDepthTest(device, 1);
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x30u;
    device->dirtyStates |= 0x20800;
    DrawContext_PrepareForMode(&port, context, 1);

    const RendererDrawItems* const items = drawItems;
    for (int32_t i = 0; i < items->itemCounts[viewport]; ++i)
    {
        const RendererDrawItem& item = items->items[viewport][i];
        const int32_t seen = this->cascade ? item.isInSecondCascade : item.isInFirstCascade;
        if (seen && WorldDrawEntry_CastsShadow(this, item.entry))
            WorldDrawEntry_Draw(item.entry, &message);
    }
    D3DDevice_Resolve(device, 4, nullptr, targets->shadowTextures[viewport][this->cascade], nullptr, 0, 0, nullptr, 0.0f, 0, nullptr);
    RenderCommandBuffer_End(commands, device);
}

// 0x82380548. The world's skyModels for the view, with stencil bit 32 set; its message has skipsAttachments clear.
void SkyModelsPass::Run()
{
    const int32_t viewport = this->viewport;
    const RendererFrameBuffer* const buffer = this->buffer;
    DrawContext* const context = this->context;
    D3DDevice* const device = context->device;
    RenderFrameMessage message = PassMessage(context, 4, buffer, viewport);
    message.skipsAttachments = 0;
    const RendererViewFrame& frame = buffer->views[viewport];
    const Matrix44 view = frame.view;
    const Matrix44 projection = frame.projection;
    DrawContext_SetView(context, &view);
    DrawContext_SetProjection(context, &projection);
    DrawContext_SetTime(context, buffer->time);
    context->objectBitsSlot = viewport;
    const RendererPlayer& player = buffer->players[viewport];
    DrawContext_SetPlayerBrush(context, player.point, player.speed, player.rideSize);
    RendererPass_SetShadowCascades(this);
    RenderCommandBuffer_BeginOnScreen(commands, device, 0, 1);
    DrawContext_PrepareForMode(&frame.viewport, context, 4);
    D3DDevice_SetViewport(device, &frame.viewport);
    SetDepthTest(device, 1);
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x60u;
    device->dirtyStates |= 0x20800;
    StencilBits_Reset(device, worker);
    StencilBits_BeginSetting(device, 32, worker);
    if (RayTracing_IsOn(buffer))
        D3DDevice_NoteForRays(device, render::RayNotes::Drawn, render::kRayMaskSky);
    SkyModels_Draw(buffer->world->skyModels, &message, viewport, device, worker, buffer);
    D3DDevice_NoteForRays(device, render::RayNotes::None, 0);
    StencilBits_EndSetting(device, 32, worker);
    RenderCommandBuffer_End(commands, device);
}

// 0x82380818. The first viewport's shadow tile: the items in it that cast shadows (flag 0x4000 or 0x80) into a
// 512-square depth map, copied through g_shadowTileCopyTarget into its place in g_farShadowMap. Else an empty buffer.
void ShadowTilePass::Run()
{
    const uint32_t tileSize = 512 * g_shadowScale;
    const int32_t viewport = this->viewport;
    const RendererFrameBuffer* const buffer = this->buffer;
    DrawContext* const context = this->context;
    D3DDevice* const device = context->device;
    if (viewport || !buffer->shadowTile.isDrawn)
    {
        const uint64_t tags[5] = {};
        D3DDevice_BeginCommandBuffer(device, *commands, 16, tags, nullptr, 0);
        D3DDevice_EndCommandBuffer(device);
        return;
    }

    const RenderFrameMessage message = PassMessage(context, 1, buffer, viewport);
    const ShadowTile& tile = buffer->shadowTile;
    context->objectBitsSlot = viewport;
    DrawContext_SetView(context, &tile.view);
    DrawContext_SetProjection(context, &tile.projection);
    context->objectBitsSlot = viewport;
    RenderCommandBuffer_BeginOnTarget(commands, device, nullptr, g_shadowTileTarget);
    SetDepthTest(device, 1);
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x30u;
    device->dirtyStates |= 0x20800;
    const D3DViewport port{0, 0, tileSize, tileSize, 0.0f, 1.0f};
    DrawContext_PrepareForMode(&port, context, 1);
    D3DDevice_SetViewport(device, &port);
    D3DDevice_Clear(device, 0, nullptr, 0x10, 0, 1.0f, 0, false);
    const RendererDrawItems* const items = drawItems;
    for (int32_t i = 0; i < items->itemCounts[viewport]; ++i)
    {
        const RendererDrawItem& item = items->items[viewport][i];
        if (item.isInShadowTile && (item.entry->flags[viewport] & 0x4080))
            WorldDrawEntry_Draw(item.entry, &message);
    }
    D3DDevice_Resolve(device, 4, nullptr, g_shadowTileTexture, nullptr, 0, 0, nullptr, 0.0f, 0, nullptr);

    device->vertexDeclaration = g_positionTextureDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_texturePixelShader);
    D3DDevice_SetTexture(device, 0, g_shadowTileTexture, SamplerBit(0));
    D3DDevice_SetSamplerMinFilter(device, 0, 0);
    D3DDevice_SetSamplerMagFilter(device, 0, 0);
    D3DDevice_SetAlphaBlendEnable(device, 0);
    D3DDevice_SetRenderTarget(device, 0, g_shadowTileCopyTarget);
    Render_DrawFullscreenTriangleUnitUV(tileSize, tileSize, device);
    const D3DRect source{0, 0, static_cast<int32_t>(tileSize), static_cast<int32_t>(tileSize)};
    const auto scale = static_cast<int32_t>(g_shadowScale);
    const int32_t point[2] = {tile.mapX * scale, tile.mapY * scale}; // D3DPOINT
    D3DDevice_Resolve(device, 0, &source, g_farShadowMap, point, 0, 0, nullptr, 0.0f, 0, nullptr);
    RenderCommandBuffer_End(commands, device);
}

// 0x82380C18. The view's items back to front without depth writes, each in its cell's lights with stencil bit 64
// set; only entries past 0.35 alpha unless g_isOnline, and flag 0x20 entries then draw first with mode 64.
void BackToFrontItemsPass::Run()
{
    constexpr float kAlphaLimit = 0.35f; // flt_820FF1F0
    const int32_t viewport = this->viewport;
    const RendererFrameBuffer* const buffer = this->buffer;
    DrawContext* const context = this->context;
    D3DDevice* const device = context->device;
    const RenderFrameMessage message = PassMessage(context, 8, buffer, viewport);
    const RenderFrameMessage entryMessage = PassMessage(context, 64, buffer, viewport);
    const RendererViewFrame& frame = buffer->views[viewport];
    const Matrix44 view = frame.view;
    const Matrix44 projection = frame.projection;
    DrawContext_SetView(context, &view);
    DrawContext_SetProjection(context, &projection);
    context->objectBitsSlot = viewport;
    RendererPass_SetShadowCascades(this);
    RenderCommandBuffer_BeginOnScreen(commands, device, 0, 1);
    DrawContext_PrepareForMode(&frame.viewport, context, 8);
    D3DDevice_SetViewport(device, &frame.viewport);
    SetDepthTest(device, 1);
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x60u;
    device->dirtyStates |= 0x20800;
    StencilBits_Reset(device, worker);
    StencilBits_BeginClearing(device, 64, worker);

    const RendererDrawItems* const items = drawItems;
    const int32_t last = items->itemCounts[viewport] - 1;
    bool first = true;
    int32_t lastCell = 0;
    EntryMotionSetter motions(device, buffer, items->drawList, viewport);
    const OcclusionView occlusionView(*buffer->world->renderer->occlusion[viewport], projection, projection);
    context->occlusion = &occlusionView;
    for (int32_t i = last; i >= 0; --i)
    {
        const RendererDrawItem& item = items->items[viewport][i];
        WorldDrawEntry* const entry = item.entry;
        if (!item.isInView && !item.isForRays)
            continue;
        if (!(entry->color[3] > kAlphaLimit) && !g_isOnline)
            continue;
        D3DDevice_NoteForRays(device, !item.isForRays ? render::RayNotes::None
                                      : item.isInView ? render::RayNotes::Drawn
                                                      : render::RayNotes::Unseen,
                              render::kRayMaskSeeThrough);
        if (!item.isInView)
        {
            NoteUnseenEntry(context, entry, &message);
            continue;
        }
        if (first || item.gridCell != lastCell)
            RendererLights_SetCellConstants(lights, context, 4, item.gridCell);
        lastCell = item.gridCell;
        RendererPass_BeginEntryStencil(this, entry);
        motions.Set(entry);
        if ((entry->flags[viewport] & 0x20) && g_isOnline)
            WorldDrawEntry_Draw(entry, &entryMessage);
        WorldDrawEntry_Draw(entry, &message);
        RendererPass_EndEntryStencil(this, entry);
        first = false;
    }
    D3DDevice_NoteForRays(device, render::RayNotes::None, 0);
    context->occlusion = nullptr;
    StencilBits_EndClearing(device, 64, worker);
    RenderCommandBuffer_End(commands, device);
}

// 0x8237F5C8. The first item flagged 0x4000 is the level model; the grids are remade when it changes, then marked
// against the four frustums, and the occluders drawn.
void DrawItemSortPass_UpdateSpatial(DrawItemSortPass* pass)
{
    const int32_t viewport = pass->viewport;
    const RendererDrawItems* const items = pass->drawItems;
    const RendererFrameBuffer* const buffer = pass->buffer;
    RenderSpatial* const spatial = pass->spatial;
    for (int32_t i = 0; i < items->itemCounts[viewport]; ++i)
    {
        const WorldDrawEntry* const entry = items->items[viewport][i].entry;
        if (!(entry->flags[viewport] & 0x4000))
            continue;
        const ModelInstance* const level = entry->model;
        if (spatial->levelModel != level)
        {
            RenderSpatial_RecreateGrids(spatial, level);
            RenderSpatial_LoadOccluders(spatial, level);
            spatial->levelModel = level;
        }
        break;
    }
    for (SpatialGrid* const grid : spatial->grids)
        std::memset(grid->cells, 0, grid->stateCount * sizeof(int32_t));

    const RendererViewFrame& frame = buffer->views[viewport];
    spatial->cameraPosition = frame.eye;
    RenderSpatial_SetFrustum(spatial, 0, &buffer->cascades[viewport][0].frustum);
    RenderSpatial_SetFrustum(spatial, 1, &buffer->cascades[viewport][1].frustum);
    RenderSpatial_SetFrustum(spatial, 2, &frame.frustum);
    if (buffer->shadowTile.isDrawn)
        RenderSpatial_SetFrustum(spatial, 3, &buffer->shadowTile.frustum);
    const Matrix44 view = Matrix_Inverse(g_inverseViewMatrix);
    RenderSpatial_DrawOccluders(spatial, &view, &frame.projection, &frame.eye);
}

// 0x8237F7F0. Tints each item seen anywhere and picks its model's levels for the view: the lowest when the screen is
// split or the player's slot asks, none past the highest for flag 0x100 or a refreshed shadow tile.
void DrawItemSortPass_PrepareModels(DrawItemSortPass* pass)
{
    const int32_t viewport = pass->viewport;
    const RendererDrawItems* const items = pass->drawItems;
    RendererFrameBuffer* const buffer = pass->buffer;
    const int32_t count = items->itemCounts[viewport];
    for (int32_t i = 0; i < count; ++i)
    {
        const RendererDrawItem& item = items->items[viewport][i];
        if (!item.isInFirstCascade && !item.isInSecondCascade && !item.isInView && !item.isInShadowTile &&
            !item.isForRays)
            continue;
        const WorldDrawEntry* const entry = item.entry;
        ModelInstance* const model = entry->model;
        ModelInstance_SetTintColor(model, entry->color);
        if (entry->flags[viewport] & 0x1000)
            RenderGraphInstance_SetTint(model->renderGraph, 0, entry->tint[0], entry->tint[1], entry->tint[2]);
        if (model->membranes.matrixBuffer)
            RenderGraphInstanceData_SetMatrixBuffer(model->renderGraph->graphData, Caff_Address(model->membranes.matrixBuffer));
        else if (const auto* bones = static_cast<const EntityBones*>(model->boneSlots[buffer->boneSlot]))
            RenderGraphInstanceData_SetMatrixBuffer(model->renderGraph->graphData, bones->vertexBuffer);
        ModelObjectState_UpdateShownObjects(&model->objectState, viewport);
        uint32_t lowest = 0;
        uint32_t highest = 0xFFFFFFFF;
        if ((entry->flags[viewport] & 0x100) || (item.isInShadowTile && buffer->shadowTile.isRefresh))
            highest = 0;
        if (buffer->cameraCount > 1 || buffer->players[viewport].isMultiplayer)
        {
            lowest = 1;
            highest = 0xFFFFFFFF;
        }
        ModelObjectState_SelectLods(&model->objectState, viewport, &buffer->views[viewport].view, entry->matrix, buffer->drawScale,
                           lowest, highest);
    }
}

// 0x8237F2E8. Culls the items against the grids and depth buffer, adds the boxes and attachments of the level's
// models, then sorts them by distance and places the shadow balls.
void DrawItemSortPass::Run()
{
    DrawItemSortPass_UpdateSpatial(this);
    RendererLights_ApplyChanges(&buffer->lightChanges, lights, spatial);
    const int32_t viewport = this->viewport;
    RendererDrawItems* const items = drawItems;
    items->hasRays = RayTracing_IsOn(buffer);
    for (int32_t i = 0; i < items->itemCounts[viewport]; ++i)
    {
        RendererDrawItem& item = items->items[viewport][i];
        const float size = item.entry->radius * 2.0f;
        const Vec4 extent{size, size, size, 0.0f};
        item.gridCell = RenderSpatial_FindGridCell(spatial, &extent, &item.entry->center);
    }
    RendererDrawItems_Cull(items, viewport, spatial, 0);
    RendererDrawItems_Cull(items, viewport, spatial, 1);
    RendererDrawItems_Cull(items, viewport, spatial, 2);

    // Only the items there before: the ones added here are already culled.
    const int32_t count = items->itemCounts[viewport];
    for (int32_t i = 0; i < count; ++i)
    {
        const uint32_t flags = items->items[viewport][i].entry->flags[viewport];
        if ((flags & 0x4000) || (flags & 0x20000))
            RendererDrawItems_AddModelParts(items, spatial, viewport, buffer->views[viewport].view, i, buffer->drawListIndex);
    }
    RayTracing_MarkItems(items, buffer, viewport);
    DrawItemSortPass_PrepareModels(this);

    // The key is the squared distance from the camera as a half float.
    const Vec4 eye = buffer->views[viewport].eye;
    for (int32_t i = 0; i < items->itemCounts[viewport]; ++i)
    {
        RendererDrawItem& item = items->items[viewport][i];
        const Vec4& centre = item.entry->center;
        const float dx = eye.x - centre.x;
        const float dy = eye.y - centre.y;
        const float dz = eye.z - centre.z;
        item.sortKey = FloatToHalf(dx * dx + dy * dy + dz * dz);
    }
    RendererDrawItems_SortByKey(items->items[viewport], items->sortBuffers[viewport], items->itemCounts[viewport]);
    RendererShadowBalls_Collect(shadowBalls, items, buffer, viewport);
    PictureMotion_NoteEntries(buffer, items->drawList, viewport);
    buffer->world->renderer->occlusion[viewport]->BeginFrame(buffer, viewport, spatial->levelModel);
}
} // namespace

// 0x821B95A8
void WorldRenderer_CreatePasses(WorldRenderer* renderer, int32_t viewport)
{
    if (renderer->hasTasks[viewport])
        return;
    RendererLights* const lights = &renderer->lights;
    for (int32_t b = 0; b < 2; ++b)
    {
        RendererFrameBuffer* const buffer = renderer->buffers[b];
        RendererDrawItems* const items = renderer->drawItems[b];
        RendererTargets* const targets = renderer->targets[b];
        renderer->sortPasses[viewport][b] =
            new DrawItemSortPass(buffer, items, lights, viewport, renderer->spatials[viewport], renderer->shadowBalls[b]);
        renderer->mapPasses[0][viewport][b] = new ShadowTilePass(buffer, items, lights, viewport, targets, 0);
        renderer->worldPasses[0][viewport][b] =
            new WorldObjectsPass(buffer, items, lights, viewport, targets, renderer->world);
        renderer->worldPasses[1][viewport][b] =
            new VolumeCloudsPass(buffer, items, lights, viewport, targets, renderer->world);
        renderer->worldPasses[2][viewport][b] =
            new FirstObjectGroupPass(buffer, items, lights, viewport, targets, renderer->world);
        renderer->worldPasses[3][viewport][b] =
            new SecondObjectGroupPass(buffer, items, lights, viewport, targets, renderer->world);
        renderer->worldPasses[4][viewport][b] =
            new ThirdObjectGroupPass(buffer, items, lights, viewport, targets, renderer->world);
        renderer->worldPasses[5][viewport][b] =
            new BloomObjectGroupPass(buffer, items, lights, viewport, targets, renderer->world);
        for (int32_t i = 0; i < 3; ++i)
            renderer->itemPasses[viewport][i][b] = new ViewItemsPass(buffer, items, lights, viewport, targets, i);
        for (int32_t i = 0; i < 2; ++i)
            renderer->mapPasses[1 + i][viewport][b] = new ShadowMapPass(buffer, items, lights, viewport, targets, i);
        renderer->mapPasses[3][viewport][b] = new ReflectionPass(buffer, items, lights, viewport, targets);
        renderer->mapPasses[4][viewport][b] = new WaterSurfacePass(buffer, items, lights, viewport, targets, 0);
        renderer->scenePasses[0][viewport][b] = new SkyModelsPass(buffer, items, nullptr, viewport, targets, 0);
        renderer->scenePasses[1][viewport][b] = new BackToFrontItemsPass(buffer, items, lights, viewport, targets, 0);
        renderer->scenePasses[2][viewport][b] =
            new WorldPatchesPass(buffer, items, lights, viewport, targets, renderer->world);
        renderer->scenePasses[3][viewport][b] =
            new ShadowBallPass(buffer, items, lights, viewport, targets, renderer->shadowBalls[b]);
        for (int32_t k = 0; k < 2; ++k)
        {
            renderer->syncTasks[0][viewport][k][b] = new AwaitWorkerTask(renderer->sortPasses[viewport][b]);
            WorkerTask* const fence = new EmptyTask;
            renderer->syncTasks[2][viewport][(k + 1) % 2][b] = fence;
            renderer->syncTasks[1][viewport][k][b] = new AwaitWorkerTask(fence);
        }
    }
    renderer->hasTasks[viewport] = 1;
}
