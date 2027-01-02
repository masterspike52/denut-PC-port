#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <span>
#include <type_traits>
#include <vector>

#include "assets/d3d_buffer.h"
#include "assets/d3d_texture.h"
#include "game/display.h"
#include "render/ray_effects.h"
#include "render/resources.h"
#include "render/shader_library.h"

// Everything a draw, clear or resolve depends on, copied from a device when the game asks for it. They're carried out
// later, so they hold no pointers to what the game can change or free but the resources' data.
namespace render
{
constexpr uint32_t kFetchConstants = 32;
constexpr uint32_t kFetchWords = 6;
constexpr uint32_t kFloatRegisters = 256;
constexpr uint32_t kSurfaceSlots = 4;

// Memory that's all given back at once.
class Arena
{
public:
    void* Allocate(size_t size)
    {
        constexpr size_t kAlignment = 16;
        size = (size + kAlignment - 1) & ~(kAlignment - 1);
        while (m_current < m_blocks.size() && m_used + size > m_blocks[m_current].size)
        {
            ++m_current;
            m_used = 0;
        }
        if (m_current == m_blocks.size())
        {
            const size_t bytes = size > kBlockBytes ? size : kBlockBytes;
            m_blocks.push_back({std::unique_ptr<std::byte[]>(new std::byte[bytes]), bytes});
        }
        std::byte* const at = m_blocks[m_current].data.get() + m_used;
        m_used += size;
        return at;
    }

    template <typename T>
    T* New(const T& value)
    {
        static_assert(std::is_trivially_destructible_v<T>);
        return new (Allocate(sizeof(T))) T(value);
    }

    template <typename T>
    std::span<T> Array(size_t count)
    {
        static_assert(std::is_trivially_destructible_v<T>);
        T* const items = static_cast<T*>(Allocate(sizeof(T) * count));
        for (size_t i = 0; i < count; ++i)
            new (items + i) T{};
        return {items, count};
    }

    void Reset()
    {
        m_current = 0;
        m_used = 0;
    }

private:
    static constexpr size_t kBlockBytes = 256 * 1024;

    struct Block
    {
        std::unique_ptr<std::byte[]> data; // aligned to 16 bytes, as new does
        size_t size;
    };

    std::vector<Block> m_blocks;
    size_t m_current = 0;
    size_t m_used = 0;
};

constexpr uint32_t kGroupRegisters = 4; // each has a bit in the masks of constants, the first the top one

// A stage's float constants.
struct ConstantBlock
{
    float values[kFloatRegisters][4];
    uint64_t version; // the same only for the same values
};
uint64_t NextConstantVersion();

// What a draw keeps of the constants: only the groups that changed since the one before, one after another from the
// first. They're put together again when it's done, a command buffer's on top of those of the device that runs it.
struct ConstantChanges
{
    uint64_t changed;
    const float (*values)[4];
    uint64_t version; // no others have the same
};

struct FetchConstant
{
    uint32_t words[kFetchWords];
};

struct StreamState
{
    D3DVertexBuffer buffer; // without data when there's none
    uint32_t offset;
    uint32_t stride;
};

// The device's words that make up a pipeline and its registers, under the names libraries/d3d.h has for them.
struct RenderStates
{
    uint32_t depthStencil; // 0x2934, depth and stencil
    uint32_t alphaTest; // 0x293C, alpha test
    uint32_t clipping; // 0x2944, clip planes and clipping
    uint32_t rasterMode; // 0x2948, culling, fill mode and depth bias
    uint32_t viewportTransform; // 0x294C, the viewport transform
    uint32_t blendModes; // 0x2E50, blending
    uint32_t blendEnable; // 0x2E54
    uint32_t colourWriteMasks; // 0x28DC, colour write masks
    uint32_t scissorTest; // 0x2E58, the scissor test
    uint32_t halfPixelOffset; // 0x29C0, the half pixel offset
    uint32_t stencilMasks; // 0x2900, stencil reference and masks, for both faces: the game never sets the others' apart
    float blendFactor[4]; // 0x28E0, the blend factor
    float alphaReference;    // 0x2904, the alpha reference
    float slopeDepthBias;    // 0x2A50, the depth biases
    float depthBias; // 0x2A54
    float clipPlane[4]; // 0x2820, clip plane 0, the only one the game uses
    float pointSizeMax;
};

struct TargetStates
{
    SurfaceInfo colors[kSurfaceSlots];
    SurfaceInfo depth;
    bool ofRunner; // a command buffer that never set any: they're those of the device that runs it
};

struct TextureFetch
{
    TextureUse use;
    uint8_t place;      // of its StackBits, in the draw constants' stacks
    D3DTexture texture; // without a width when none is bound
};

struct SamplerFetch
{
    SamplerUse use;
    FetchConstant fetch; // what it says of the levels to use has the texture's own in it
};

struct ShaderState
{
    const Program* program;
    const void* data; // ShaderReference::Data()
    const ConstantChanges* changes; // null when it has no use for constants
    std::span<const TextureFetch> textures;
    std::span<const SamplerFetch> samplers;
};

struct DrawState
{
    ShaderState vertex;
    ShaderState pixel; // without a program to draw no colours
    const D3DVertexDeclaration* declaration;
    uint32_t boolConstants[8];
    std::span<const StreamState> streams;
    D3DIndexBuffer indices;

    RenderStates states;
    TargetStates targets;
    float viewport[6]; // x, y, width, height, minZ, maxZ
    D3DRect scissor;
    uint32_t tileMasks[2]; // two bits for each screen tile to draw in, or 0 for all; both have to let it
    const float (*motion)[4]; // four rows, as D3DDevice_SetMotion gets them, or null for none
    bool together;            // D3DDevice_SetDrawsTogether's
    bool isGlow;              // it's see-through and shines by itself, such as portals and holograms
};

// What a command buffer leaves open, mostly from the device that runs it. Other draws have it filled in with their own.
struct RunState
{
    const ConstantBlock* constants[2]; // the vertex and the pixel shader's
    const TargetStates* targets;
    uint32_t tileMask; // the first
    bool inTile;       // places are from the corner of the tile it's drawn in, not from the screen's
};

enum class DrawKind : uint8_t
{
    Vertices,
    Indexed,
    Tessellated,
};

struct DrawParameters
{
    DrawKind kind;
    uint32_t primitive; // a D3DPRIMITIVETYPE
    int32_t baseVertex;
    uint32_t start; // the first vertex, index or patch
    uint32_t count; // of vertices, indices or patches
};

struct KeptDraw;

struct DrawCommand
{
    DrawState state;
    DrawParameters parameters;

    // When there are any, it's these that are drawn, in order. The state has what they share, down to the shadows.
    const KeptDraw* models;
    uint32_t modelCount;
    bool modelsReadShadows;
};

struct ClearCommand
{
    TargetStates targets;
    std::span<const D3DRect> rects; // the whole surfaces when empty
    uint32_t flags;                 // D3DCLEAR
    bool discards;                  // what they have won't be read anymore, and nothing is cleared
    float color[4];
    float depth;
    uint32_t stencil;
};

struct ResolveCommand
{
    TargetStates targets;
    uint32_t flags; // D3DRESOLVE
    bool hasSource;
    D3DRect source;
    D3DTexture dest;
    int32_t destX;
    int32_t destY;
    uint32_t destLevel;
    uint32_t destSlice;
    float clearColor[4];
    float clearDepth;
    uint32_t clearStencil;
};

// Darkens the corners of what the targets have so far, or mirrors it in its shiny surfaces.
struct ScenePassCommand
{
    TargetStates targets;
    float viewport[4]; // x, y, width, height
    float projection[4]; // the depth's scale and offset, and one over the scales of x and y
    uint32_t samples; // around each texel, or on the way of its ray
    bool isHalfSize; // it's worked out in half the size
    bool tracesRays; // through the scene, instead of over the picture
};

// What rays look from: the same view as a ScenePassCommand's.
struct RayPassCommand
{
    TargetStates targets;
    float viewport[4];
    float projection[4];
    RaySettings settings;
};

// Has rays draw what still water at a height mirrors of the scene that the targets have.
struct RayWaterCommand
{
    TargetStates targets;
    TargetStates picture; // whose first colour it's drawn to
    float height;
};

struct SmoothEdgesCommand
{
    TargetStates targets;
    bool isThorough; // SMAA instead of FXAA
};
} // namespace render
