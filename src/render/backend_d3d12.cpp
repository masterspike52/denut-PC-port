#include "render/backend.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <d3d12.h>
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cfloat>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "render/heap_pool_d3d12.h"

namespace render
{
namespace
{
using Microsoft::WRL::ComPtr;

constexpr uint32_t kFramesInFlight = 3;
constexpr uint32_t kBackBufferCount = 3;
constexpr size_t kMaxAllocators = 16;
constexpr uint32_t kMostPipelineWorkers = 8;
constexpr uint32_t kMostWarmersInGame = 2; // of those, for the shaders that aren't needed soon

constexpr uint32_t kUploadBlockSize = 8u << 20;
constexpr size_t kMaxIdleBlocks = 16; // staging starts with as many, since making one can take milliseconds
constexpr uint64_t kMaxPendingStaging = 256ull << 20; // written between submits before the backend submits by itself
constexpr uint32_t kZerosSize = 65536;                // the most a constant buffer can hold

constexpr uint32_t kRawSlots = kMaxRawSlot - kFirstRawSlot;
constexpr uint32_t kMemorySlots = kMaxMemorySlot - kFirstMemorySlot;
constexpr uint32_t kViewKindCount = static_cast<uint32_t>(ViewKind::StencilMultisample) + 1;

// The shader visible heap starts with tables of nulls for shaders that read nothing, then comes the ring.
constexpr uint32_t kNullTextureTable = 0;
constexpr uint32_t kNullRawTable = kNullTextureTable + kMaxTextureSlot;
constexpr uint32_t kNullMemoryTable = kNullRawTable + kRawSlots;
constexpr uint32_t kRingStart = kNullMemoryTable + kMemorySlots;
constexpr uint32_t kRingSize = 512u << 10;
constexpr uint32_t kMaxDrawDescriptors = 2 * kMaxTextureSlot + kRawSlots + kMemorySlots;
constexpr uint32_t kSamplerHeapSize = D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE;
constexpr uint32_t kViewHeapSize = 1024;

// The constants of each stage come first, so that stage * kConstantSlots + slot is a parameter.
enum RootParameter : UINT
{
    kRootConstants = 0,
    kRootVertexTextures = kStageCount * kConstantSlots,
    kRootVertexRaw,
    kRootVertexMemory,
    kRootPixelTextures,
    kRootVertexSamplers,
    kRootPixelSamplers,
    kRootParameterCount,
};

constexpr D3D12_RESOURCE_STATES kShaderRead =
    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
constexpr D3D12_RESOURCE_STATES kBufferRead =
    D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_INDEX_BUFFER |
    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_COPY_SOURCE;

template <typename T>
constexpr T AlignUp(T value, T alignment)
{
    return (value + alignment - 1) / alignment * alignment;
}

constexpr uint32_t LevelSize(uint32_t size, uint32_t level)
{
    return std::max(1u, size >> level);
}

constexpr bool IsBlockCompressed(Format format)
{
    return (format >= DXGI_FORMAT_BC1_TYPELESS && format <= DXGI_FORMAT_BC5_SNORM) ||
           (format >= DXGI_FORMAT_BC6H_TYPELESS && format <= DXGI_FORMAT_BC7_UNORM_SRGB);
}

D3D12_RESOURCE_DESC BufferDesc(uint64_t size, D3D12_RESOURCE_FLAGS flags)
{
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = size;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Flags = flags;
    return desc;
}

bool Holds(D3D12_RESOURCE_STATES state, D3D12_RESOURCE_STATES need)
{
    return need == D3D12_RESOURCE_STATE_COMMON ? state == need : (state & need) == need;
}

// For structs without padding.
template <typename T>
struct BytesHash
{
    size_t operator()(const T& value) const
    {
        static_assert(sizeof(T) % sizeof(uint32_t) == 0);
        std::array<uint32_t, sizeof(T) / sizeof(uint32_t)> words;
        std::memcpy(words.data(), &value, sizeof(T));

        uint64_t hash = 0xCBF29CE484222325ull;
        for (const uint32_t word : words)
        {
            hash = (hash ^ word) * 0x100000001B3ull;
            hash ^= hash >> 29;
        }
        return static_cast<size_t>(hash);
    }
};

template <typename T>
struct BytesEqual
{
    bool operator()(const T& left, const T& right) const
    {
        return std::memcmp(&left, &right, sizeof(T)) == 0;
    }
};

// Handles are a slot's index plus one, with the slot's generation above it so that stale ones find nothing.
template <typename Id, typename Item>
class SlotMap
{
public:
    Id Add(std::unique_ptr<Item> item)
    {
        uint32_t index;
        if (free_.empty())
        {
            if (slots_.size() >= kIndexMask)
                return Id::None;
            index = static_cast<uint32_t>(slots_.size());
            slots_.emplace_back();
        }
        else
        {
            index = free_.front();
            free_.pop_front();
        }
        slots_[index].item = std::move(item);
        return static_cast<Id>((slots_[index].generation << kIndexBits) | (index + 1));
    }

    Item* Find(Id id) const
    {
        const uint32_t index = IndexOf(id);
        return index < slots_.size() ? slots_[index].item.get() : nullptr;
    }

    std::unique_ptr<Item> Remove(Id id)
    {
        const uint32_t index = IndexOf(id);
        if (index >= slots_.size() || !slots_[index].item)
            return nullptr;
        slots_[index].generation = (slots_[index].generation + 1) & (UINT32_MAX >> kIndexBits);
        free_.push_back(index);
        return std::move(slots_[index].item);
    }

private:
    static constexpr uint32_t kIndexBits = 20;
    static constexpr uint32_t kIndexMask = (1u << kIndexBits) - 1;

    struct Slot
    {
        uint32_t generation = 0;
        std::unique_ptr<Item> item;
    };

    uint32_t IndexOf(Id id) const
    {
        const uint32_t value = static_cast<uint32_t>(id);
        const uint32_t index = (value & kIndexMask) - 1;
        return index < slots_.size() && slots_[index].generation == value >> kIndexBits ? index : UINT32_MAX;
    }

    std::vector<Slot> slots_;
    std::deque<uint32_t> free_;
};

// A descriptor the shaders can't see. Its handle gets reused after it's freed, but its serial never does; 0 is none.
struct View
{
    D3D12_CPU_DESCRIPTOR_HANDLE handle{};
    uint64_t serial = 0;
};

class ViewPool
{
public:
    void Init(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type)
    {
        device_ = device;
        type_ = type;
        step_ = device->GetDescriptorHandleIncrementSize(type);
    }

    View Allocate()
    {
        if (free_.empty() && !Grow())
            return {};
        const View view{free_.back(), ++serial_};
        free_.pop_back();
        return view;
    }

    void Free(View& view)
    {
        if (view.serial)
            free_.push_back(view.handle);
        view = {};
    }

private:
    bool Grow()
    {
        D3D12_DESCRIPTOR_HEAP_DESC desc = {};
        desc.Type = type_;
        desc.NumDescriptors = kViewHeapSize;
        ComPtr<ID3D12DescriptorHeap> heap;
        if (FAILED(device_->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&heap))))
            return false;

        D3D12_CPU_DESCRIPTOR_HANDLE handle = heap->GetCPUDescriptorHandleForHeapStart();
        for (uint32_t i = 0; i < kViewHeapSize; ++i, handle.ptr += step_)
            free_.push_back(handle);
        heaps_.push_back(std::move(heap));
        return true;
    }

    ID3D12Device* device_ = nullptr;
    D3D12_DESCRIPTOR_HEAP_TYPE type_ = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    uint32_t step_ = 0;
    uint64_t serial_ = 0;
    std::vector<ComPtr<ID3D12DescriptorHeap>> heaps_;
    std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> free_;
};

struct ShaderView
{
    ViewKind kind;
    uint32_t firstLevel;
    View view;
};

struct Texture
{
    TextureDesc desc;
    ComPtr<ID3D12Resource> resource;
    HeapPlace place;
    D3D12_RESOURCE_DESC resourceDesc;
    uint32_t layers; // 1 for a volume
    uint32_t planes; // depth and stencil are apart

    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    std::vector<D3D12_RESOURCE_STATES> mixed; // of each subresource, while they differ
    uint64_t copied = 0;                      // a bit for each subresource copied to since the last barrier

    std::vector<ShaderView> views;
    View target; // of level 0, for colour or depth
    View readOnlyDepth;

    std::unique_ptr<Texture> shadow; // what draws read when they also write the texture
    uint64_t targetDraw = 0;         // the last draws that had it as a target, and that filled the shadow
    uint64_t shadowDraw = 0;

    uint32_t SubresourceCount() const
    {
        return desc.levels * layers * planes;
    }

    uint32_t Subresource(uint32_t slice, uint32_t level, uint32_t plane) const
    {
        const uint32_t layer = desc.kind == TextureKind::Volume ? 0 : slice;
        return level + (layer + plane * layers) * desc.levels;
    }

    bool Has(uint32_t slice, uint32_t level) const
    {
        if (level >= desc.levels)
            return false;
        return slice < (desc.kind == TextureKind::Volume ? LevelSize(desc.depth, level) : layers);
    }
};

struct Buffer
{
    ComPtr<ID3D12Resource> resource;
    HeapPlace place;
    D3D12_GPU_VIRTUAL_ADDRESS address = 0;
    uint32_t size = 0;
    bool upload = false; // always readable, never written by the GPU

    // Buffers go back to the common state after each submit, so the state only counts for the list it was set in.
    uint64_t list = 0;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    bool promoted = false;
    uint32_t copiedFrom = 0; // the range copied to since the last barrier
    uint32_t copiedTo = 0;

    // Descriptors of the parts that draws have read as raw memory, as copying one is much faster than making it.
    struct RawPart
    {
        uint32_t offset;
        uint32_t size;
        View view;
    };
    std::vector<RawPart> rawParts;

    std::unique_ptr<Buffer> shadow; // what draws read when they also write the buffer
    uint64_t memoryDraw = 0;       // the last draws that write it, and that it had its barrier for
    uint64_t barrierDraw = 0;
};

struct PendingRead
{
    ComPtr<ID3D12Resource> memory;
    uint64_t fence;
    uint64_t pitch;
    uint64_t rowSize;
    uint32_t rows; // 1 for a buffer
};

struct ShaderInput
{
    std::string semantic;
    uint32_t index;
};

struct Shader
{
    Stage stage;
    std::vector<uint8_t> code;

    // What it declares, a bit for each slot; everything when that isn't known.
    uint64_t textures = UINT64_MAX;
    uint64_t raw = UINT64_MAX;
    uint32_t memory = (1u << kMemorySlots) - 1;
    uint32_t samplers = (1u << kMaxSamplerSlot) - 1;
    std::array<ViewKind, kMaxTextureSlot> views{};
    std::vector<ShaderInput> inputs;
};

struct UploadBlock
{
    ComPtr<ID3D12Resource> resource;
    uint8_t* memory = nullptr;
    uint32_t size = 0;
    uint32_t used = 0;
    BufferId id = BufferId::None; // once it has slices of the caller's
    uint64_t fence = 0;
};

struct UploadArena
{
    std::unique_ptr<UploadBlock> current;
    std::vector<std::unique_ptr<UploadBlock>> full;
    std::deque<std::unique_ptr<UploadBlock>> busy; // in the order of their fences
    std::vector<std::unique_ptr<UploadBlock>> idle;
};

struct UploadSpace
{
    UploadBlock* block;
    uint32_t offset;
};

// The strip cut value isn't in PipelineState, but Direct3D 12 has it in the pipeline.
struct PipelineKey
{
    PipelineState state;
    uint32_t stripCut;
};

struct SamplerKey
{
    uint32_t count;
    std::array<SamplerState, kMaxSamplerSlot> states;
};

// Only the slots in filled mean anything: clearing all of them for every draw would take longer than the draw.
struct TextureViews
{
    struct SlotView
    {
        D3D12_CPU_DESCRIPTOR_HANDLE handle;
        uint64_t serial;
    };
    std::array<SlotView, kMaxTextureSlot> views;
    uint64_t filled = 0;
    uint32_t count = 0;

    void Set(uint32_t slot, const View& view)
    {
        views[slot] = {view.handle, view.serial};
        filled |= 1ull << slot;
        count = std::max(count, slot + 1);
    }

    bool Has(uint32_t slot) const { return (filled >> slot & 1) != 0 && views[slot].serial != 0; }
    uint64_t SerialAt(uint32_t slot) const { return Has(slot) ? views[slot].serial : 0; }
};
static_assert(kMaxTextureSlot <= 64);

struct TextureTable
{
    bool set = false;
    uint32_t count = 0;
    std::array<uint64_t, kMaxTextureSlot> serials{};
};

struct RawView
{
    ID3D12Resource* resource;
    Buffer* buffer; // whose resource it is, and which is only good during the draw
    uint32_t offset;
    uint32_t size;
};

template <uint32_t Slots>
struct RawTable
{
    bool set = false;
    uint64_t filled = 0; // a bit for each slot with a descriptor
    uint64_t viewed = 0; // and for those that aren't null, the only ones that views has
    std::array<RawView, Slots> views;

    void Set(uint32_t slot, const RawView& view)
    {
        views[slot] = view;
        viewed |= 1ull << slot;
    }

    bool Matches(const RawTable& other) const
    {
        if (!set || !other.set || filled != other.filled || viewed != other.viewed)
            return false;
        for (uint64_t left = viewed; left; left &= left - 1)
        {
            const auto slot = static_cast<uint32_t>(std::countr_zero(left));
            const RawView& a = views[slot];
            const RawView& b = other.views[slot];
            if (a.resource != b.resource || a.offset != b.offset || a.size != b.size)
                return false;
        }
        return true;
    }

    void Take(const RawTable& other)
    {
        set = other.set;
        filled = other.filled;
        viewed = other.viewed;
        for (uint64_t left = viewed; left; left &= left - 1)
        {
            const auto slot = static_cast<uint32_t>(std::countr_zero(left));
            views[slot] = other.views[slot];
        }
    }
};

struct SamplerTable
{
    bool set = false;
    SamplerKey key;
    D3D12_GPU_DESCRIPTOR_HANDLE handle;
};

struct BoundTables
{
    TextureTable vertexTextures;
    TextureTable pixelTextures;
    RawTable<kRawSlots> raw;
    RawTable<kMemorySlots> memory;
    SamplerTable vertexSamplers;
    SamplerTable pixelSamplers;
};

// What the command list has set. No resource or pipeline in it can go away before the list has finished.
struct Bound
{
    bool started = false; // whether a draw has set all of it
    ID3D12PipelineState* pipeline = nullptr;
    uint8_t topology = 0;

    uint32_t targetCount = 0;
    std::array<uint64_t, kMaxTargets> targets{};
    uint64_t depthTarget = 0;

    Viewport viewport{};
    Rect scissor{};
    std::array<float, 4> blendFactor{};
    uint32_t stencilRef = 0;

    std::array<D3D12_VERTEX_BUFFER_VIEW, kMaxVertexBuffers> vertexBuffers{};
    D3D12_INDEX_BUFFER_VIEW indices{};
    std::array<D3D12_GPU_VIRTUAL_ADDRESS, kStageCount * kConstantSlots> constants{};
    BoundTables tables;
};

bool IsArrayed(TextureKind kind)
{
    return kind == TextureKind::Array || kind == TextureKind::Cube;
}

bool Fits(const TextureDesc& desc, ViewKind view)
{
    const bool twoDimensional = desc.kind != TextureKind::Volume && desc.kind != TextureKind::Line;
    const bool multisampled = desc.samples > 1;
    switch (view)
    {
    case ViewKind::Flat:
    case ViewKind::Array:
        return twoDimensional && !multisampled;
    case ViewKind::Volume:
        return desc.kind == TextureKind::Volume;
    case ViewKind::Cube:
        return desc.kind == TextureKind::Cube;
    case ViewKind::Multisample:
        return twoDimensional && multisampled;
    case ViewKind::Line:
        return desc.kind == TextureKind::Line;
    case ViewKind::Stencil:
        return desc.format == kDepthFormat && twoDimensional && !multisampled;
    case ViewKind::StencilMultisample:
        return desc.format == kDepthFormat && twoDimensional && multisampled;
    }
    return false;
}

D3D12_SHADER_RESOURCE_VIEW_DESC ShaderViewDesc(Format format, ViewKind kind, uint32_t firstLevel, uint32_t levels,
                                               uint32_t layers)
{
    const bool stencil = kind == ViewKind::Stencil || kind == ViewKind::StencilMultisample;

    D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
    desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    if (stencil)
        desc.Format = DXGI_FORMAT_X32_TYPELESS_G8X24_UINT;
    else if (format == kDepthFormat)
        desc.Format = DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    else
        desc.Format = static_cast<DXGI_FORMAT>(format);

    switch (kind)
    {
    case ViewKind::Flat:
    case ViewKind::Stencil:
        desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        desc.Texture2D.MostDetailedMip = firstLevel;
        desc.Texture2D.MipLevels = levels;
        desc.Texture2D.PlaneSlice = stencil ? 1 : 0;
        break;
    case ViewKind::Volume:
        desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
        desc.Texture3D.MostDetailedMip = firstLevel;
        desc.Texture3D.MipLevels = levels;
        break;
    case ViewKind::Cube:
        desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
        desc.TextureCube.MostDetailedMip = firstLevel;
        desc.TextureCube.MipLevels = levels;
        break;
    case ViewKind::Array:
        desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        desc.Texture2DArray.MostDetailedMip = firstLevel;
        desc.Texture2DArray.MipLevels = levels;
        desc.Texture2DArray.ArraySize = layers;
        break;
    case ViewKind::Multisample:
    case ViewKind::StencilMultisample:
        desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
        break;
    case ViewKind::Line:
        desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE1D;
        desc.Texture1D.MostDetailedMip = firstLevel;
        desc.Texture1D.MipLevels = levels;
        break;
    }
    return desc;
}

D3D12_SHADER_RESOURCE_VIEW_DESC RawReadDesc(uint32_t offset, uint32_t size)
{
    D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
    desc.Format = DXGI_FORMAT_R32_TYPELESS;
    desc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
    desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    desc.Buffer.FirstElement = offset / 4;
    desc.Buffer.NumElements = AlignUp(size, 4u) / 4;
    desc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
    return desc;
}

D3D12_UNORDERED_ACCESS_VIEW_DESC RawWriteDesc(uint32_t offset, uint32_t size)
{
    D3D12_UNORDERED_ACCESS_VIEW_DESC desc = {};
    desc.Format = DXGI_FORMAT_R32_TYPELESS;
    desc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    desc.Buffer.FirstElement = offset / 4;
    desc.Buffer.NumElements = AlignUp(size, 4u) / 4;
    desc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
    return desc;
}

SamplerState DefaultSampler()
{
    SamplerState state = {};
    state.filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    std::fill(std::begin(state.address), std::end(state.address),
              static_cast<uint8_t>(D3D12_TEXTURE_ADDRESS_MODE_CLAMP));
    state.maxLevel = UINT8_MAX;
    return state;
}

D3D12_SAMPLER_DESC SamplerDesc(const SamplerState& state)
{
    const auto addressMode = [](uint8_t mode)
    {
        return static_cast<D3D12_TEXTURE_ADDRESS_MODE>(std::clamp<uint8_t>(mode, D3D12_TEXTURE_ADDRESS_MODE_WRAP,
                                                                           D3D12_TEXTURE_ADDRESS_MODE_MIRROR_ONCE));
    };

    D3D12_SAMPLER_DESC desc = {};
    desc.Filter = static_cast<D3D12_FILTER>(state.filter);
    desc.AddressU = addressMode(state.address[0]);
    desc.AddressV = addressMode(state.address[1]);
    desc.AddressW = addressMode(state.address[2]);
    desc.MipLODBias = std::clamp(state.bias, D3D12_MIP_LOD_BIAS_MIN, D3D12_MIP_LOD_BIAS_MAX);
    desc.MaxAnisotropy = std::clamp<UINT>(state.anisotropy, 1, D3D12_MAX_MAXANISOTROPY);
    desc.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    if (state.border == 2)
        std::fill(std::begin(desc.BorderColor), std::end(desc.BorderColor), 1.0f);
    else if (state.border == 1)
        desc.BorderColor[3] = 1.0f;
    desc.MaxLOD = state.maxLevel == UINT8_MAX ? FLT_MAX : static_cast<float>(state.maxLevel);
    return desc;
}

D3D12_PRIMITIVE_TOPOLOGY_TYPE TopologyType(uint8_t topology)
{
    switch (topology)
    {
    case D3D_PRIMITIVE_TOPOLOGY_POINTLIST:
        return D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
    case D3D_PRIMITIVE_TOPOLOGY_LINELIST:
    case D3D_PRIMITIVE_TOPOLOGY_LINESTRIP:
    case D3D_PRIMITIVE_TOPOLOGY_LINELIST_ADJ:
    case D3D_PRIMITIVE_TOPOLOGY_LINESTRIP_ADJ:
        return D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
    default:
        return D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    }
}

// Direct3D 11 always cuts indexed strips at the highest index.
D3D12_INDEX_BUFFER_STRIP_CUT_VALUE StripCut(const DrawCall& draw)
{
    const uint8_t topology = draw.pipeline.topology;
    const bool strip = topology == D3D_PRIMITIVE_TOPOLOGY_LINESTRIP ||
                       topology == D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP ||
                       topology == D3D_PRIMITIVE_TOPOLOGY_LINESTRIP_ADJ ||
                       topology == D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP_ADJ;
    if (!strip || draw.indices.buffer == BufferId::None)
        return D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
    return draw.indexSize == 4 ? D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_0xFFFFFFFF
                               : D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_0xFFFF;
}

bool WritesDepthOrStencil(const PipelineState& state)
{
    return (state.depthEnable && state.depthWrite) || (state.stencilEnable && state.stencilWriteMask);
}

D3D12_RENDER_TARGET_BLEND_DESC BlendDesc(const BlendTarget& blend)
{
    D3D12_RENDER_TARGET_BLEND_DESC desc = {};
    desc.SrcBlend = desc.SrcBlendAlpha = D3D12_BLEND_ONE;
    desc.DestBlend = desc.DestBlendAlpha = D3D12_BLEND_ZERO;
    desc.BlendOp = desc.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    desc.LogicOp = D3D12_LOGIC_OP_NOOP;
    desc.RenderTargetWriteMask = blend.writeMask;
    if (blend.enable)
    {
        desc.BlendEnable = TRUE;
        desc.SrcBlend = static_cast<D3D12_BLEND>(blend.source);
        desc.DestBlend = static_cast<D3D12_BLEND>(blend.dest);
        desc.BlendOp = static_cast<D3D12_BLEND_OP>(blend.op);
        desc.SrcBlendAlpha = static_cast<D3D12_BLEND>(blend.sourceAlpha);
        desc.DestBlendAlpha = static_cast<D3D12_BLEND>(blend.destAlpha);
        desc.BlendOpAlpha = static_cast<D3D12_BLEND_OP>(blend.opAlpha);
    }
    return desc;
}

D3D12_DEPTH_STENCILOP_DESC StencilDesc(const StencilFace& face)
{
    D3D12_DEPTH_STENCILOP_DESC desc = {};
    desc.StencilFailOp = static_cast<D3D12_STENCIL_OP>(face.fail);
    desc.StencilDepthFailOp = static_cast<D3D12_STENCIL_OP>(face.depthFail);
    desc.StencilPassOp = static_cast<D3D12_STENCIL_OP>(face.pass);
    desc.StencilFunc = static_cast<D3D12_COMPARISON_FUNC>(face.func);
    return desc;
}

D3D12_DEPTH_STENCIL_DESC DepthStencilDesc(const PipelineState& state)
{
    D3D12_DEPTH_STENCIL_DESC desc = {};
    desc.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    desc.FrontFace = {D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP,
                      D3D12_COMPARISON_FUNC_ALWAYS};
    desc.BackFace = desc.FrontFace;
    if (state.depthTarget && state.depthEnable)
    {
        desc.DepthEnable = TRUE;
        desc.DepthWriteMask = state.depthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
        desc.DepthFunc = static_cast<D3D12_COMPARISON_FUNC>(state.depthFunc);
    }
    if (state.depthTarget && state.stencilEnable)
    {
        desc.StencilEnable = TRUE;
        desc.StencilReadMask = state.stencilReadMask;
        desc.StencilWriteMask = state.stencilWriteMask;
        desc.FrontFace = StencilDesc(state.front);
        desc.BackFace = StencilDesc(state.back);
    }
    return desc;
}

ViewKind DeclaredView(const D3D11_SHADER_INPUT_BIND_DESC& desc)
{
    const bool integer = desc.ReturnType == D3D_RETURN_TYPE_UINT;
    switch (desc.Dimension)
    {
    case D3D_SRV_DIMENSION_TEXTURE1D:
        return ViewKind::Line;
    case D3D_SRV_DIMENSION_TEXTURE2DARRAY:
        return ViewKind::Array;
    case D3D_SRV_DIMENSION_TEXTURE2DMS:
        return integer ? ViewKind::StencilMultisample : ViewKind::Multisample;
    case D3D_SRV_DIMENSION_TEXTURE3D:
        return ViewKind::Volume;
    case D3D_SRV_DIMENSION_TEXTURECUBE:
        return ViewKind::Cube;
    default:
        return integer ? ViewKind::Stencil : ViewKind::Flat;
    }
}

// The bits of a binding's slots, counted from the first slot there is.
uint64_t SlotBits(const D3D11_SHADER_INPUT_BIND_DESC& desc, uint32_t first, uint32_t count)
{
    uint64_t bits = 0;
    for (uint32_t i = 0; i < desc.BindCount && i < count; ++i)
    {
        const uint32_t slot = desc.BindPoint + i;
        if (slot >= first && slot - first < count)
            bits |= 1ull << (slot - first);
    }
    return bits;
}

// A null descriptor must have the dimension the shader declares, and draws don't list every slot.
void Reflect(Shader& shader)
{
    ComPtr<ID3D11ShaderReflection> reflection;
    D3D11_SHADER_DESC desc = {};
    if (FAILED(D3DReflect(shader.code.data(), shader.code.size(), IID_PPV_ARGS(&reflection))) ||
        FAILED(reflection->GetDesc(&desc)))
        return;

    shader.textures = 0;
    shader.raw = 0;
    shader.memory = 0;
    shader.samplers = 0;
    for (UINT i = 0; i < desc.BoundResources; ++i)
    {
        D3D11_SHADER_INPUT_BIND_DESC binding = {};
        if (FAILED(reflection->GetResourceBindingDesc(i, &binding)))
            continue;
        if (binding.Type == D3D_SIT_TEXTURE)
        {
            const uint64_t bits = SlotBits(binding, 0, kMaxTextureSlot);
            shader.textures |= bits;
            for (uint64_t left = bits; left; left &= left - 1)
                shader.views[static_cast<size_t>(std::countr_zero(left))] = DeclaredView(binding);
        }
        else if (binding.Type == D3D_SIT_BYTEADDRESS)
            shader.raw |= SlotBits(binding, kFirstRawSlot, kRawSlots);
        else if (binding.Type == D3D_SIT_UAV_RWBYTEADDRESS)
            shader.memory |= static_cast<uint32_t>(SlotBits(binding, kFirstMemorySlot, kMemorySlots));
        else if (binding.Type == D3D_SIT_SAMPLER)
            shader.samplers |= static_cast<uint32_t>(SlotBits(binding, 0, kMaxSamplerSlot));
    }

    for (UINT i = 0; i < desc.InputParameters; ++i)
    {
        D3D11_SIGNATURE_PARAMETER_DESC input = {};
        if (SUCCEEDED(reflection->GetInputParameterDesc(i, &input)) && input.SystemValueType == D3D_NAME_UNDEFINED)
            shader.inputs.push_back({input.SemanticName, input.SemanticIndex});
    }
}

D3D12_TEXTURE_COPY_LOCATION SubresourceLocation(const Texture& texture, uint32_t subresource)
{
    D3D12_TEXTURE_COPY_LOCATION location = {};
    location.pResource = texture.resource.Get();
    location.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    location.SubresourceIndex = subresource;
    return location;
}

D3D12_TEXTURE_COPY_LOCATION BufferLocation(ID3D12Resource* buffer, const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& footprint)
{
    D3D12_TEXTURE_COPY_LOCATION location = {};
    location.pResource = buffer;
    location.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    location.PlacedFootprint = footprint;
    return location;
}

bool Fail(std::string* why, const char* what, HRESULT result)
{
    if (why)
    {
        char code[16];
        std::snprintf(code, sizeof(code), "0x%08lX", static_cast<unsigned long>(result));
        *why = std::string("Direct3D 12: ") + what + " (" + code + ")";
    }
    return false;
}

class D3D12Backend final : public Backend
{
public:
    D3D12Backend() = default;
    D3D12Backend(const D3D12Backend&) = delete;
    D3D12Backend& operator=(const D3D12Backend&) = delete;
    ~D3D12Backend() override;

    bool Init(HWND window, uint32_t width, uint32_t height, std::string* why);

    bool CanDrawTo(Format format) override;
    TextureId CreateTexture(const TextureDesc& desc) override;
    void DestroyTexture(TextureId texture) override;
    BufferId CreateBuffer(uint32_t size) override;
    void DestroyBuffer(BufferId buffer) override;
    ShaderId CreateShader(Stage stage, std::span<const uint8_t> bytecode) override;
    void DestroyShader(ShaderId shader) override;
    LayoutId CreateLayout(std::span<const LayoutElement> elements, ShaderId shader) override;
    void WarmPixelShaders(ShaderId vertex, std::span<const std::span<const uint8_t>> pixels,
                          uint32_t firstCount) override;

    void WriteTexture(TextureId texture, uint32_t slice, uint32_t level, const void* data, uint32_t rowPitch,
                      uint32_t slicePitch) override;
    void WriteBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size) override;
    BufferSlice Upload(UploadKind kind, const void* data, uint32_t size) override;

    bool ReadTexture(TextureId texture, uint32_t slice, uint32_t level, void* out, uint32_t rowPitch) override;
    bool ReadBuffer(BufferId buffer, uint32_t offset, void* out, uint32_t size) override;
    ReadId BeginReadTexture(TextureId texture) override;
    ReadId BeginReadBuffer(BufferId buffer, uint32_t offset, uint32_t size) override;
    ReadState FinishRead(ReadId read, bool wait, void* out, uint32_t rowPitch) override;
    void DropRead(ReadId read) override;

    void CopyTexture(TextureId dest, uint32_t destSlice, uint32_t destLevel, uint32_t destX, uint32_t destY,
                     TextureId source, uint32_t sourceSlice, uint32_t sourceLevel, const Rect& rect) override;
    void ResolveTexture(TextureId dest, TextureId source) override;

    void ClearColor(TextureId target, const float (&color)[4]) override;
    void ClearDepth(TextureId target, bool clearDepth, bool clearStencil, float depth, uint8_t stencil) override;

    void Draw(const DrawCall& draw) override;
    uint32_t TakeDrawsLeftOut() override { return std::exchange(drawsLeftOut_, 0u); }

    void Submit() override;
    void WaitIdle() override;

    TextureId BackBuffer() override;
    void BackBufferSize(uint32_t* width, uint32_t* height) override;
    void Present(uint32_t syncInterval) override;
    void Resize(uint32_t width, uint32_t height) override;

private:
    // Another thread may be making it until ready is set, under pipelineMutex_; it doesn't change after that.
    struct Pipeline
    {
        ComPtr<ID3D12PipelineState> object; // null when it can't be made
        bool ready = false;
    };
    // Has copies of all a pipeline is made from, for the thread that makes it.
    struct PipelineJob
    {
        Pipeline* pipeline;
        PipelineKey key;
        std::array<std::vector<uint8_t>, kStageCount> code;
        std::vector<D3D12_INPUT_ELEMENT_DESC> layout;
        bool isReplaceable; // the general pixel shader draws the same until it's made
    };
    using PipelineMap = std::unordered_map<PipelineKey, Pipeline, BytesHash<PipelineKey>, BytesEqual<PipelineKey>>;
    using SamplerMap = std::unordered_map<SamplerKey, D3D12_GPU_DESCRIPTOR_HANDLE, BytesHash<SamplerKey>,
                                          BytesEqual<SamplerKey>>;

    struct Fenced
    {
        uint64_t fence;
        ComPtr<ID3D12Pageable> object;
        HeapPool* pool;
        HeapPlace place;
    };
    struct FencedAllocator
    {
        uint64_t fence;
        ComPtr<ID3D12CommandAllocator> allocator;
    };
    struct FencedHeap
    {
        uint64_t fence;
        ComPtr<ID3D12DescriptorHeap> heap;
    };
    struct RingMark
    {
        uint64_t fence;
        uint64_t head;
    };

    HRESULT CreateDevice(IDXGIFactory4* factory);
    HRESULT CreateRootSignature();
    bool CreateDescriptors();
    HRESULT CreateSwapChain(IDXGIFactory4* factory, HWND window, uint32_t width, uint32_t height);
    bool CreateBackBuffers();
    void ReleaseBackBuffers();

    ComPtr<ID3D12Resource> CreateBufferResource(D3D12_HEAP_TYPE heap, uint64_t size);
    std::unique_ptr<Buffer> MakeBuffer(uint32_t size);
    std::unique_ptr<Texture> MakeTexture(const TextureDesc& desc);
    bool CreateTargetViews(Texture& texture);
    ComPtr<ID3D12DescriptorHeap> CreateVisibleHeap(D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t count);

    ID3D12GraphicsCommandList* Record();
    void OpenList();
    void SetHeaps();
    void Flush();
    void Signal();
    bool IsComplete(uint64_t fence) const;
    void WaitFor(uint64_t fence);
    uint64_t UseFence() const;
    void Collect();
    void ReclaimRing();
    void Retire(ComPtr<ID3D12Pageable> object, HeapPool* pool = nullptr, const HeapPlace& place = {});
    void RetireTexture(Texture& texture);
    void RetireBuffer(Buffer& buffer);

    std::unique_ptr<UploadBlock> MakeUploadBlock(uint32_t size);
    UploadSpace AllocateUpload(UploadArena& arena, uint32_t size, uint32_t alignment);
    static void RetireUploads(UploadArena& arena, uint64_t fence);
    void ReclaimUploads(UploadArena& arena);
    UploadSpace AllocateStaging(uint64_t size, uint32_t alignment);
    bool ReserveReadback(uint64_t size);

    void Transition(ID3D12Resource* resource, uint32_t subresource, D3D12_RESOURCE_STATES before,
                    D3D12_RESOURCE_STATES after);
    void FlushBarriers();
    void UseTexture(Texture& texture, D3D12_RESOURCE_STATES need);
    void UseSubresource(Texture& texture, uint32_t subresource, D3D12_RESOURCE_STATES need);
    void UseBuffer(Buffer& buffer, D3D12_RESOURCE_STATES need);
    void PrepareTextureCopy(Texture& texture, uint32_t subresource);
    void PrepareBufferCopy(Buffer& buffer, uint32_t offset, uint32_t size);

    Texture* RefreshShadow(Texture& texture);

    View ViewOf(Texture& texture, ViewKind kind, uint32_t firstLevel);
    ID3D12PipelineState* FindPipeline(const DrawCall& draw, ShaderId pixel, bool* isComing);
    bool FillPipelineJob(PipelineJob* job) const;
    ComPtr<ID3D12PipelineState> MakePipeline(const PipelineJob& job) const; // on any thread
    void QueuePipeline(PipelineJob job);                                    // with pipelineMutex_ held, like the next
    void WaitForPipeline(Pipeline& pipeline, std::unique_lock<std::mutex>& lock);
    void StartPipelineWorkers();
    void PipelineWorker();
    bool CanWarm() const; // with pipelineMutex_ held
    void WarmPixelShader(std::span<const uint8_t> pixel) const;

    void ReserveDescriptors();
    uint32_t AllocateDescriptors(uint32_t count);
    D3D12_CPU_DESCRIPTOR_HANDLE CpuDescriptor(uint32_t index) const;
    D3D12_GPU_DESCRIPTOR_HANDLE GpuDescriptor(uint32_t index) const;
    void QueueDescriptorCopy(uint32_t index, D3D12_CPU_DESCRIPTOR_HANDLE source);

    SamplerKey MakeSamplerKey(const DrawCall& draw, Stage stage, const Shader* shader) const;
    void SwitchSamplerHeap();
    D3D12_GPU_DESCRIPTOR_HANDLE FindSamplers(const SamplerKey& key);
    void BindSamplers(const DrawCall& draw, const Shader* vertex, const Shader* pixel);

    Buffer* PrepareRead(const BufferSlice& slice, D3D12_RESOURCE_STATES need, uint32_t* size);
    View RawViewOf(const RawView& wanted);
    void FillNulls(TextureViews& views, const Shader& shader) const;
    void BindTextures(UINT parameter, const TextureViews& views, TextureTable& bound);
    template <uint32_t Slots>
    void BindRaw(UINT parameter, RawTable<Slots>& wanted, uint64_t forced, uint32_t nullTable, RawTable<Slots>& bound);

    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<ID3D12RootSignature> rootSignature_;
    D3D12_RESOURCE_BINDING_TIER bindingTier_ = D3D12_RESOURCE_BINDING_TIER_1;
    uint32_t memorySlots_ = kMemorySlots;

    ComPtr<ID3D12Fence> fence_;
    HANDLE fenceEvent_ = nullptr;
    uint64_t lastFence_ = 0; // the last one signalled
    uint64_t nextFence_ = 1;

    ComPtr<ID3D12GraphicsCommandList> list_;
    ComPtr<ID3D12CommandAllocator> allocator_;
    std::deque<FencedAllocator> allocators_;
    uint64_t listSerial_ = 0;
    uint64_t drawSerial_ = 0;
    bool recorded_ = false; // whether the list has anything worth submitting
    std::vector<D3D12_RESOURCE_BARRIER> barriers_; // empty between calls
    Bound bound_;

    ComPtr<IDXGISwapChain3> swapChain_;
    UINT swapChainFlags_ = 0;
    std::array<TextureId, kBackBufferCount> backBuffers_{};
    std::array<uint64_t, kFramesInFlight> frameFences_{};
    uint32_t frame_ = 0;

    SlotMap<TextureId, Texture> textures_;
    SlotMap<BufferId, Buffer> buffers_;
    SlotMap<ShaderId, Shader> shaders_;
    SlotMap<ReadId, PendingRead> reads_;
    std::vector<std::vector<D3D12_INPUT_ELEMENT_DESC>> layouts_;
    PipelineMap pipelines_;
    const PipelineMap::value_type* lastPipeline_ = nullptr; // a ready one
    uint32_t drawsLeftOut_ = 0;

    std::mutex pipelineMutex_;
    std::condition_variable pipelineQueued_;
    std::condition_variable pipelineReady_;
    std::deque<PipelineJob> pipelineJobs_;
    std::vector<std::thread> pipelineWorkers_;
    bool pipelinesEnd_ = false;
    Shader warmVertex_{}; // this and the pixel shaders don't change once the workers read them
    std::vector<std::span<const uint8_t>> warmPixels_;
    size_t warmFirst_ = 0;
    size_t warmNext_ = 0;
    uint32_t warming_ = 0;
    HeapPool bufferHeaps_;
    HeapPool textureHeaps_;
    std::deque<Fenced> graveyard_;

    UploadArena slices_;  // the caller's, until Submit
    UploadArena staging_; // copied from, until the list is submitted
    uint64_t stagingPending_ = 0;
    ComPtr<ID3D12Resource> zeros_;
    ComPtr<ID3D12Resource> readback_;
    uint64_t readbackSize_ = 0;

    ViewPool resourceViews_;
    ViewPool targetViews_;
    ViewPool depthViews_;
    std::array<View, kViewKindCount> nullViews_{};
    View nullRaw_;
    View nullMemory_;
    View nullTarget_;
    View nullDepth_;

    ComPtr<ID3D12DescriptorHeap> descriptorHeap_;
    D3D12_CPU_DESCRIPTOR_HANDLE descriptorCpu_{};
    D3D12_GPU_DESCRIPTOR_HANDLE descriptorGpu_{};
    uint32_t descriptorStep_ = 0;
    uint64_t ringHead_ = 0; // both only grow, and wrap when used
    uint64_t ringTail_ = 0;
    std::deque<RingMark> ringMarks_;
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE, kMaxDrawDescriptors> copyDest_{};
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE, kMaxDrawDescriptors> copySource_{};
    uint32_t copyCount_ = 0;

    ComPtr<ID3D12DescriptorHeap> samplerHeap_;
    uint32_t samplerStep_ = 0;
    uint32_t samplersUsed_ = 0;
    SamplerMap samplerTables_;
    std::deque<FencedHeap> samplerHeaps_; // full ones
};

D3D12Backend::~D3D12Backend()
{
    {
        const std::lock_guard lock(pipelineMutex_);
        pipelinesEnd_ = true;
    }
    pipelineQueued_.notify_all();
    for (std::thread& worker : pipelineWorkers_)
        worker.join();
    if (list_ && fence_ && fenceEvent_)
        D3D12Backend::WaitIdle();
    if (fenceEvent_)
        ::CloseHandle(fenceEvent_);
}

HRESULT D3D12Backend::CreateDevice(IDXGIFactory4* factory)
{
    ComPtr<IDXGIFactory6> factory6;
    factory->QueryInterface(IID_PPV_ARGS(&factory6));

    HRESULT result = DXGI_ERROR_NOT_FOUND;
    for (UINT i = 0;; ++i)
    {
        ComPtr<IDXGIAdapter1> adapter;
        const HRESULT found = factory6 ? factory6->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                                              IID_PPV_ARGS(&adapter))
                                       : factory->EnumAdapters1(i, &adapter);
        if (FAILED(found))
            return result;

        DXGI_ADAPTER_DESC1 desc = {};
        if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
            continue;
        result = ::D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device_));
        if (SUCCEEDED(result))
            return result;
    }
}

HRESULT D3D12Backend::CreateRootSignature()
{
    const auto range = [](D3D12_DESCRIPTOR_RANGE_TYPE type, UINT count, UINT firstSlot)
    {
        D3D12_DESCRIPTOR_RANGE desc = {};
        desc.RangeType = type;
        desc.NumDescriptors = count;
        desc.BaseShaderRegister = firstSlot;
        return desc;
    };
    const D3D12_DESCRIPTOR_RANGE textures = range(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kMaxTextureSlot, 0);
    const D3D12_DESCRIPTOR_RANGE raw = range(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kRawSlots, kFirstRawSlot);
    const D3D12_DESCRIPTOR_RANGE memory = range(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, memorySlots_, kFirstMemorySlot);
    const D3D12_DESCRIPTOR_RANGE samplers = range(D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, kMaxSamplerSlot, 0);

    std::array<D3D12_ROOT_PARAMETER, kRootParameterCount> parameters = {};
    constexpr D3D12_SHADER_VISIBILITY kStages[kStageCount] = {
        D3D12_SHADER_VISIBILITY_VERTEX, D3D12_SHADER_VISIBILITY_GEOMETRY, D3D12_SHADER_VISIBILITY_PIXEL};
    for (uint32_t stage = 0; stage < kStageCount; ++stage)
    {
        for (uint32_t slot = 0; slot < kConstantSlots; ++slot)
        {
            D3D12_ROOT_PARAMETER& parameter = parameters[kRootConstants + stage * kConstantSlots + slot];
            parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            parameter.Descriptor.ShaderRegister = slot;
            parameter.ShaderVisibility = kStages[stage];
        }
    }
    const auto table = [&](RootParameter index, const D3D12_DESCRIPTOR_RANGE& ranges, D3D12_SHADER_VISIBILITY stage)
    {
        parameters[index].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[index].DescriptorTable.NumDescriptorRanges = 1;
        parameters[index].DescriptorTable.pDescriptorRanges = &ranges;
        parameters[index].ShaderVisibility = stage;
    };
    table(kRootVertexTextures, textures, D3D12_SHADER_VISIBILITY_VERTEX);
    table(kRootVertexRaw, raw, D3D12_SHADER_VISIBILITY_VERTEX);
    table(kRootVertexMemory, memory, D3D12_SHADER_VISIBILITY_VERTEX);
    table(kRootPixelTextures, textures, D3D12_SHADER_VISIBILITY_PIXEL);
    table(kRootVertexSamplers, samplers, D3D12_SHADER_VISIBILITY_VERTEX);
    table(kRootPixelSamplers, samplers, D3D12_SHADER_VISIBILITY_PIXEL);

    // Version 1.0 leaves descriptors and data volatile, which is what the rings and written buffers need.
    D3D12_ROOT_SIGNATURE_DESC desc = {};
    desc.NumParameters = static_cast<UINT>(parameters.size());
    desc.pParameters = parameters.data();
    desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS;

    ComPtr<ID3DBlob> blob;
    ComPtr<ID3DBlob> errors;
    const HRESULT result = ::D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1_0, &blob, &errors);
    if (FAILED(result))
        return result;
    return device_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                        IID_PPV_ARGS(&rootSignature_));
}

ComPtr<ID3D12DescriptorHeap> D3D12Backend::CreateVisibleHeap(D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t count)
{
    D3D12_DESCRIPTOR_HEAP_DESC desc = {};
    desc.Type = type;
    desc.NumDescriptors = count;
    desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    ComPtr<ID3D12DescriptorHeap> heap;
    if (FAILED(device_->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&heap))))
        return nullptr;
    return heap;
}

bool D3D12Backend::CreateDescriptors()
{
    resourceViews_.Init(device_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    targetViews_.Init(device_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    depthViews_.Init(device_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV);

    descriptorHeap_ = CreateVisibleHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kRingStart + kRingSize);
    samplerHeap_ = CreateVisibleHeap(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, kSamplerHeapSize);
    if (!descriptorHeap_ || !samplerHeap_)
        return false;
    descriptorCpu_ = descriptorHeap_->GetCPUDescriptorHandleForHeapStart();
    descriptorGpu_ = descriptorHeap_->GetGPUDescriptorHandleForHeapStart();
    descriptorStep_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    samplerStep_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);

    for (uint32_t i = 0; i < kViewKindCount; ++i)
    {
        nullViews_[i] = resourceViews_.Allocate();
        if (!nullViews_[i].serial)
            return false;
        const D3D12_SHADER_RESOURCE_VIEW_DESC desc =
            ShaderViewDesc(DXGI_FORMAT_R8G8B8A8_UNORM, static_cast<ViewKind>(i), 0, 1, 1);
        device_->CreateShaderResourceView(nullptr, &desc, nullViews_[i].handle);
    }

    const D3D12_SHADER_RESOURCE_VIEW_DESC rawDesc = RawReadDesc(0, 4);
    const D3D12_UNORDERED_ACCESS_VIEW_DESC memoryDesc = RawWriteDesc(0, 4);
    D3D12_RENDER_TARGET_VIEW_DESC targetDesc = {};
    targetDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    targetDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    D3D12_DEPTH_STENCIL_VIEW_DESC depthDesc = {};
    depthDesc.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    depthDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;

    nullRaw_ = resourceViews_.Allocate();
    nullMemory_ = resourceViews_.Allocate();
    nullTarget_ = targetViews_.Allocate();
    nullDepth_ = depthViews_.Allocate();
    if (!nullRaw_.serial || !nullMemory_.serial || !nullTarget_.serial || !nullDepth_.serial)
        return false;
    device_->CreateShaderResourceView(nullptr, &rawDesc, nullRaw_.handle);
    device_->CreateUnorderedAccessView(nullptr, nullptr, &memoryDesc, nullMemory_.handle);
    device_->CreateRenderTargetView(nullptr, &targetDesc, nullTarget_.handle);
    device_->CreateDepthStencilView(nullptr, &depthDesc, nullDepth_.handle);

    for (uint32_t i = 0; i < kRingStart; ++i)
    {
        const View& null = i < kNullRawTable      ? nullViews_[static_cast<size_t>(ViewKind::Flat)]
                           : i < kNullMemoryTable ? nullRaw_
                                                  : nullMemory_;
        device_->CopyDescriptorsSimple(1, CpuDescriptor(i), null.handle, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    }
    return true;
}

HRESULT D3D12Backend::CreateSwapChain(IDXGIFactory4* factory, HWND window, uint32_t width, uint32_t height)
{
    ComPtr<IDXGIFactory5> factory5;
    BOOL tearing = FALSE;
    if (SUCCEEDED(factory->QueryInterface(IID_PPV_ARGS(&factory5))) &&
        SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing))) &&
        tearing)
        swapChainFlags_ = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;

    DXGI_SWAP_CHAIN_DESC1 desc = {};
    desc.Width = width;
    desc.Height = height;
    desc.Format = static_cast<DXGI_FORMAT>(kBackBufferFormat);
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = kBackBufferCount;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    desc.Flags = swapChainFlags_;

    ComPtr<IDXGISwapChain1> swapChain;
    HRESULT result = factory->CreateSwapChainForHwnd(queue_.Get(), window, &desc, nullptr, nullptr, &swapChain);
    if (FAILED(result))
        return result;
    factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);
    return swapChain.As(&swapChain_);
}

bool D3D12Backend::CreateBackBuffers()
{
    for (uint32_t i = 0; i < kBackBufferCount; ++i)
    {
        auto texture = std::make_unique<Texture>();
        if (FAILED(swapChain_->GetBuffer(i, IID_PPV_ARGS(&texture->resource))))
            return false;
        texture->resourceDesc = texture->resource->GetDesc();
        texture->desc = {kBackBufferFormat, TextureKind::Flat, static_cast<uint32_t>(texture->resourceDesc.Width),
                         texture->resourceDesc.Height, 1, 1, 1, true};
        texture->layers = 1;
        texture->planes = 1;
        if (!CreateTargetViews(*texture))
            return false;
        backBuffers_[i] = textures_.Add(std::move(texture));
    }
    return true;
}

// Only once the GPU is idle: the swap chain can't be resized while anything still holds its buffers.
void D3D12Backend::ReleaseBackBuffers()
{
    for (TextureId& id : backBuffers_)
    {
        if (const std::unique_ptr<Texture> texture = textures_.Remove(id))
        {
            texture->resource.Reset();
            RetireTexture(*texture);
        }
        id = TextureId::None;
    }
}

bool D3D12Backend::Init(HWND window, uint32_t width, uint32_t height, std::string* why)
{
    UINT factoryFlags = 0;
#ifdef _DEBUG
    ComPtr<ID3D12Debug> debug;
    if (SUCCEEDED(::D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))
    {
        debug->EnableDebugLayer();
        factoryFlags = DXGI_CREATE_FACTORY_DEBUG;
    }
#endif
    ComPtr<IDXGIFactory4> factory;
    HRESULT result = ::CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(&factory));
    if (FAILED(result) && factoryFlags)
        result = ::CreateDXGIFactory2(0, IID_PPV_ARGS(&factory));
    if (FAILED(result))
        return Fail(why, "no DXGI factory", result);

    result = CreateDevice(factory.Get());
    if (FAILED(result))
        return Fail(why, "no graphics card that supports it", result);

    D3D12_FEATURE_DATA_D3D12_OPTIONS options = {};
    if (SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options))))
        bindingTier_ = options.ResourceBindingTier;

    constexpr D3D_FEATURE_LEVEL kLevels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_11_1};
    D3D12_FEATURE_DATA_FEATURE_LEVELS levels = {};
    levels.NumFeatureLevels = static_cast<UINT>(std::size(kLevels));
    levels.pFeatureLevelsRequested = kLevels;
    const bool level11_1 =
        SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &levels, sizeof(levels))) &&
        levels.MaxSupportedFeatureLevel >= D3D_FEATURE_LEVEL_11_1;
    if (bindingTier_ == D3D12_RESOURCE_BINDING_TIER_1 && !level11_1)
        memorySlots_ = 8; // all that such hardware has

    D3D12_COMMAND_QUEUE_DESC queueDesc = {};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    result = device_->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue_));
    if (FAILED(result))
        return Fail(why, "no command queue", result);

    result = device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_));
    if (FAILED(result))
        return Fail(why, "no fence", result);
    fenceEvent_ = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!fenceEvent_)
        return Fail(why, "no fence event", HRESULT_FROM_WIN32(::GetLastError()));
    bufferHeaps_.Init(device_.Get(), D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS);
    textureHeaps_.Init(device_.Get(), D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES);

    result = CreateRootSignature();
    if (FAILED(result))
        return Fail(why, "no root signature", result);
    if (!CreateDescriptors())
        return Fail(why, "no descriptor heaps", device_->GetDeviceRemovedReason());

    zeros_ = CreateBufferResource(D3D12_HEAP_TYPE_UPLOAD, kZerosSize);
    void* zeros = nullptr;
    if (!zeros_ || FAILED(zeros_->Map(0, nullptr, &zeros)))
        return Fail(why, "no upload memory", device_->GetDeviceRemovedReason());
    std::memset(zeros, 0, kZerosSize);
    zeros_->Unmap(0, nullptr);
    while (staging_.idle.size() < kMaxIdleBlocks)
    {
        std::unique_ptr<UploadBlock> block = MakeUploadBlock(kUploadBlockSize);
        if (!block)
            break;
        staging_.idle.push_back(std::move(block));
    }

    ComPtr<ID3D12CommandAllocator> allocator;
    result = device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator));
    if (FAILED(result))
        return Fail(why, "no command allocator", result);
    result = device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr,
                                        IID_PPV_ARGS(&list_));
    if (FAILED(result))
        return Fail(why, "no command list", result);
    list_->Close();
    allocators_.push_back({0, std::move(allocator)});
    OpenList();

    result = CreateSwapChain(factory.Get(), window, width, height);
    if (FAILED(result))
        return Fail(why, "no swap chain for the window", result);
    if (!CreateBackBuffers())
        return Fail(why, "no back buffers", device_->GetDeviceRemovedReason());
    return true;
}

ComPtr<ID3D12Resource> D3D12Backend::CreateBufferResource(D3D12_HEAP_TYPE heap, uint64_t size)
{
    D3D12_HEAP_PROPERTIES properties = {};
    properties.Type = heap;
    D3D12_RESOURCE_DESC desc = BufferDesc(size, D3D12_RESOURCE_FLAG_NONE);
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    if (heap == D3D12_HEAP_TYPE_UPLOAD)
        state = D3D12_RESOURCE_STATE_GENERIC_READ;
    else if (heap == D3D12_HEAP_TYPE_READBACK)
        state = D3D12_RESOURCE_STATE_COPY_DEST;
    else
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    ComPtr<ID3D12Resource> resource;
    if (FAILED(device_->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr,
                                                IID_PPV_ARGS(&resource))))
        return nullptr;
    return resource;
}

std::unique_ptr<Buffer> D3D12Backend::MakeBuffer(uint32_t size)
{
    auto buffer = std::make_unique<Buffer>();
    const uint64_t bytes = AlignUp<uint64_t>(std::max(size, 1u), 256);
    constexpr uint64_t kAlignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
    buffer->place = bufferHeaps_.Allocate(AlignUp(bytes, kAlignment), kAlignment);
    if (buffer->place.block)
    {
        const D3D12_RESOURCE_DESC desc = BufferDesc(bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        if (FAILED(device_->CreatePlacedResource(HeapPool::HeapOf(buffer->place), buffer->place.offset, &desc,
                                                 D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                 IID_PPV_ARGS(&buffer->resource))))
        {
            bufferHeaps_.Free(buffer->place);
            buffer->place = {};
        }
    }
    if (!buffer->resource)
        buffer->resource = CreateBufferResource(D3D12_HEAP_TYPE_DEFAULT, bytes);
    if (!buffer->resource)
        return nullptr;
    buffer->address = buffer->resource->GetGPUVirtualAddress();
    buffer->size = size;
    return buffer;
}

std::unique_ptr<Texture> D3D12Backend::MakeTexture(const TextureDesc& desc)
{
    if (!desc.width || !desc.height || !desc.depth || !desc.levels)
        return nullptr;

    const bool depth = desc.format == kDepthFormat;
    auto texture = std::make_unique<Texture>();
    texture->desc = desc;
    texture->desc.samples = std::max(1u, desc.samples);
    texture->layers = IsArrayed(desc.kind) ? desc.depth : 1;
    texture->planes = depth ? 2 : 1;

    D3D12_RESOURCE_DESC& resource = texture->resourceDesc;
    resource = {};
    resource.Dimension = desc.kind == TextureKind::Volume ? D3D12_RESOURCE_DIMENSION_TEXTURE3D
                         : desc.kind == TextureKind::Line ? D3D12_RESOURCE_DIMENSION_TEXTURE1D
                                                          : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    resource.Width = desc.width;
    resource.Height = desc.kind == TextureKind::Line ? 1 : desc.height;
    resource.DepthOrArraySize = static_cast<UINT16>(desc.kind == TextureKind::Volume ? desc.depth : texture->layers);
    resource.MipLevels = static_cast<UINT16>(desc.levels);
    resource.Format = depth ? DXGI_FORMAT_R32G8X24_TYPELESS : static_cast<DXGI_FORMAT>(desc.format);
    resource.SampleDesc.Count = texture->desc.samples;
    resource.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;

    D3D12_CLEAR_VALUE clear = {};
    if (depth)
    {
        resource.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        clear.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
        clear.DepthStencil.Depth = 1.0f;
    }
    else if (desc.target || texture->desc.samples > 1)
    {
        resource.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        clear.Format = static_cast<DXGI_FORMAT>(desc.format);
    }

    if (resource.Flags == D3D12_RESOURCE_FLAG_NONE)
    {
        const D3D12_RESOURCE_ALLOCATION_INFO need = device_->GetResourceAllocationInfo(0, 1, &resource);
        texture->place = textureHeaps_.Allocate(need.SizeInBytes, need.Alignment);
        if (texture->place.block &&
            FAILED(device_->CreatePlacedResource(HeapPool::HeapOf(texture->place), texture->place.offset, &resource,
                                                 D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                 IID_PPV_ARGS(&texture->resource))))
        {
            textureHeaps_.Free(texture->place);
            texture->place = {};
        }
    }

    D3D12_HEAP_PROPERTIES properties = {};
    properties.Type = D3D12_HEAP_TYPE_DEFAULT;
    if (!texture->resource &&
        FAILED(device_->CreateCommittedResource(
            &properties, D3D12_HEAP_FLAG_NONE, &resource, D3D12_RESOURCE_STATE_COMMON,
            resource.Flags != D3D12_RESOURCE_FLAG_NONE ? &clear : nullptr, IID_PPV_ARGS(&texture->resource))))
        return nullptr;
    if (resource.Flags != D3D12_RESOURCE_FLAG_NONE && !CreateTargetViews(*texture))
    {
        RetireTexture(*texture);
        return nullptr;
    }
    return texture;
}

bool D3D12Backend::CreateTargetViews(Texture& texture)
{
    const bool multisampled = texture.desc.samples > 1;
    ID3D12Resource* resource = texture.resource.Get();

    if (texture.desc.format == kDepthFormat)
    {
        D3D12_DEPTH_STENCIL_VIEW_DESC desc = {};
        desc.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
        if (texture.desc.kind == TextureKind::Line)
            desc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE1D;
        else if (IsArrayed(texture.desc.kind))
        {
            desc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
            desc.Texture2DArray.ArraySize = texture.layers;
        }
        else
            desc.ViewDimension = multisampled ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;

        texture.target = depthViews_.Allocate();
        texture.readOnlyDepth = depthViews_.Allocate();
        if (!texture.target.serial || !texture.readOnlyDepth.serial)
            return false;
        device_->CreateDepthStencilView(resource, &desc, texture.target.handle);
        desc.Flags = D3D12_DSV_FLAG_READ_ONLY_DEPTH | D3D12_DSV_FLAG_READ_ONLY_STENCIL;
        device_->CreateDepthStencilView(resource, &desc, texture.readOnlyDepth.handle);
        return true;
    }

    D3D12_RENDER_TARGET_VIEW_DESC desc = {};
    desc.Format = static_cast<DXGI_FORMAT>(texture.desc.format);
    if (texture.desc.kind == TextureKind::Volume)
    {
        desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE3D;
        desc.Texture3D.WSize = texture.desc.depth;
    }
    else if (texture.desc.kind == TextureKind::Line)
        desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE1D;
    else if (IsArrayed(texture.desc.kind))
    {
        desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
        desc.Texture2DArray.ArraySize = texture.layers;
    }
    else
        desc.ViewDimension = multisampled ? D3D12_RTV_DIMENSION_TEXTURE2DMS : D3D12_RTV_DIMENSION_TEXTURE2D;

    texture.target = targetViews_.Allocate();
    if (!texture.target.serial)
        return false;
    device_->CreateRenderTargetView(resource, &desc, texture.target.handle);
    return true;
}

ID3D12GraphicsCommandList* D3D12Backend::Record()
{
    recorded_ = true;
    return list_.Get();
}

void D3D12Backend::OpenList()
{
    ComPtr<ID3D12CommandAllocator> allocator;
    if (allocators_.size() < kMaxAllocators && !IsComplete(allocators_.front().fence))
        device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator));
    if (!allocator)
    {
        WaitFor(allocators_.front().fence);
        allocator = std::move(allocators_.front().allocator);
        allocators_.pop_front();
        allocator->Reset();
    }
    allocator_ = std::move(allocator);

    list_->Reset(allocator_.Get(), nullptr);
    ++listSerial_;
    recorded_ = false;
    bound_ = {};
    SetHeaps();
    list_->SetGraphicsRootSignature(rootSignature_.Get());
}

// Tables set before a change of heaps don't count any more.
void D3D12Backend::SetHeaps()
{
    ID3D12DescriptorHeap* const heaps[] = {descriptorHeap_.Get(), samplerHeap_.Get()};
    list_->SetDescriptorHeaps(static_cast<UINT>(std::size(heaps)), heaps);
    bound_.tables = {};
}

// Hands the list to the GPU but, unlike Submit, leaves the caller's upload slices usable.
void D3D12Backend::Flush()
{
    if (!recorded_)
        return;
    if (SUCCEEDED(list_->Close()))
    {
        ID3D12CommandList* const lists[] = {list_.Get()};
        queue_->ExecuteCommandLists(1, lists);
    }
    Signal();

    allocators_.push_back({lastFence_, std::move(allocator_)});
    ringMarks_.push_back({lastFence_, ringHead_});
    RetireUploads(staging_, lastFence_);
    stagingPending_ = 0;
    OpenList();
    Collect();
}

void D3D12Backend::Signal()
{
    queue_->Signal(fence_.Get(), nextFence_);
    lastFence_ = nextFence_++;
}

bool D3D12Backend::IsComplete(uint64_t fence) const
{
    return fence_->GetCompletedValue() >= fence;
}

void D3D12Backend::WaitFor(uint64_t fence)
{
    if (!IsComplete(fence) && SUCCEEDED(fence_->SetEventOnCompletion(fence, fenceEvent_)))
        ::WaitForSingleObject(fenceEvent_, INFINITE);
}

// The fence after which nothing given to the backend so far is in use.
uint64_t D3D12Backend::UseFence() const
{
    return recorded_ ? nextFence_ : lastFence_;
}

void D3D12Backend::Collect()
{
    while (!graveyard_.empty() && IsComplete(graveyard_.front().fence))
    {
        Fenced& dead = graveyard_.front();
        dead.object.Reset();
        if (dead.pool)
            dead.pool->Free(dead.place);
        graveyard_.pop_front();
    }
    ReclaimRing();
    ReclaimUploads(slices_);
    ReclaimUploads(staging_);
}

void D3D12Backend::ReclaimRing()
{
    while (!ringMarks_.empty() && IsComplete(ringMarks_.front().fence))
    {
        ringTail_ = ringMarks_.front().head;
        ringMarks_.pop_front();
    }
}

void D3D12Backend::Retire(ComPtr<ID3D12Pageable> object, HeapPool* pool, const HeapPlace& place)
{
    if (object)
        graveyard_.push_back({UseFence(), std::move(object), pool, place});
}

// The descriptors are free at once, since command lists have their own copies of them.
void D3D12Backend::RetireTexture(Texture& texture)
{
    Retire(std::move(texture.resource), &textureHeaps_, texture.place);
    for (ShaderView& view : texture.views)
        resourceViews_.Free(view.view);
    texture.views.clear();
    ViewPool& pool = texture.desc.format == kDepthFormat ? depthViews_ : targetViews_;
    pool.Free(texture.target);
    pool.Free(texture.readOnlyDepth);
    if (texture.shadow)
        RetireTexture(*texture.shadow);
}

void D3D12Backend::RetireBuffer(Buffer& buffer)
{
    Retire(std::move(buffer.resource), &bufferHeaps_, buffer.place);
    for (Buffer::RawPart& part : buffer.rawParts)
        resourceViews_.Free(part.view);
    buffer.rawParts.clear();
    if (buffer.shadow)
        RetireBuffer(*buffer.shadow);
}

std::unique_ptr<UploadBlock> D3D12Backend::MakeUploadBlock(uint32_t size)
{
    auto block = std::make_unique<UploadBlock>();
    block->resource = CreateBufferResource(D3D12_HEAP_TYPE_UPLOAD, size);
    const D3D12_RANGE nothing = {};
    void* memory = nullptr;
    if (!block->resource || FAILED(block->resource->Map(0, &nothing, &memory)))
        return nullptr;
    block->memory = static_cast<uint8_t*>(memory);
    block->size = size;
    return block;
}

UploadSpace D3D12Backend::AllocateUpload(UploadArena& arena, uint32_t size, uint32_t alignment)
{
    if (arena.current)
    {
        const uint32_t offset = AlignUp(arena.current->used, alignment);
        if (static_cast<uint64_t>(offset) + size <= arena.current->size)
        {
            arena.current->used = offset + size;
            return {arena.current.get(), offset};
        }
    }

    // Something big gets a block of its own, so that the rest of the current one isn't wasted.
    if (size > kUploadBlockSize / 2)
    {
        std::unique_ptr<UploadBlock> block = MakeUploadBlock(size);
        if (!block)
            return {};
        block->used = size;
        arena.full.push_back(std::move(block));
        return {arena.full.back().get(), 0};
    }

    if (arena.current)
        arena.full.push_back(std::move(arena.current));
    if (arena.idle.empty())
        arena.current = MakeUploadBlock(kUploadBlockSize);
    else
    {
        arena.current = std::move(arena.idle.back());
        arena.idle.pop_back();
    }
    if (!arena.current)
        return {};
    arena.current->used = size;
    return {arena.current.get(), 0};
}

// The current block stays: what comes next goes behind what the GPU reads.
void D3D12Backend::RetireUploads(UploadArena& arena, uint64_t fence)
{
    for (std::unique_ptr<UploadBlock>& block : arena.full)
    {
        block->fence = fence;
        arena.busy.push_back(std::move(block));
    }
    arena.full.clear();
}

void D3D12Backend::ReclaimUploads(UploadArena& arena)
{
    while (!arena.busy.empty() && IsComplete(arena.busy.front()->fence))
    {
        std::unique_ptr<UploadBlock> block = std::move(arena.busy.front());
        arena.busy.pop_front();
        if (block->size == kUploadBlockSize && arena.idle.size() < kMaxIdleBlocks)
        {
            block->used = 0;
            arena.idle.push_back(std::move(block));
        }
        else
            buffers_.Remove(block->id);
    }
}

// Call it before recording, since it may submit what there is to keep the memory for copies in bounds.
UploadSpace D3D12Backend::AllocateStaging(uint64_t size, uint32_t alignment)
{
    if (size > UINT32_MAX - alignment)
        return {};
    if (stagingPending_ + size > kMaxPendingStaging)
        Flush();
    stagingPending_ += size;
    return AllocateUpload(staging_, static_cast<uint32_t>(size), alignment);
}

bool D3D12Backend::ReserveReadback(uint64_t size)
{
    if (readback_ && readbackSize_ >= size)
        return true;
    // Every read waits for its copy, so nothing uses the old one any more.
    readbackSize_ = AlignUp<uint64_t>(size, 65536);
    readback_ = CreateBufferResource(D3D12_HEAP_TYPE_READBACK, readbackSize_);
    return readback_ != nullptr;
}

void D3D12Backend::Transition(ID3D12Resource* resource, uint32_t subresource, D3D12_RESOURCE_STATES before,
                              D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = subresource;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    barriers_.push_back(barrier);
}

void D3D12Backend::FlushBarriers()
{
    if (barriers_.empty())
        return;
    Record()->ResourceBarrier(static_cast<UINT>(barriers_.size()), barriers_.data());
    barriers_.clear();
}

void D3D12Backend::UseTexture(Texture& texture, D3D12_RESOURCE_STATES need)
{
    if (texture.mixed.empty())
    {
        if (Holds(texture.state, need))
            return;
        Transition(texture.resource.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, texture.state, need);
    }
    else
    {
        for (uint32_t i = 0; i < texture.mixed.size(); ++i)
        {
            if (texture.mixed[i] != need)
                Transition(texture.resource.Get(), i, texture.mixed[i], need);
        }
        texture.mixed.clear();
    }
    texture.state = need;
    texture.copied = 0;
}

void D3D12Backend::UseSubresource(Texture& texture, uint32_t subresource, D3D12_RESOURCE_STATES need)
{
    if (texture.SubresourceCount() == 1)
    {
        UseTexture(texture, need);
        return;
    }
    if (texture.mixed.empty())
    {
        if (Holds(texture.state, need))
            return;
        texture.mixed.assign(texture.SubresourceCount(), texture.state);
    }
    D3D12_RESOURCE_STATES& state = texture.mixed[subresource];
    if (Holds(state, need))
        return;
    Transition(texture.resource.Get(), subresource, state, need);
    state = need;
}

void D3D12Backend::UseBuffer(Buffer& buffer, D3D12_RESOURCE_STATES need)
{
    if (buffer.upload)
        return;
    if (buffer.list != listSerial_)
    {
        buffer.list = listSerial_;
        buffer.state = D3D12_RESOURCE_STATE_COMMON;
    }

    const bool reads = (need & ~kBufferRead) == 0;
    if (buffer.state == D3D12_RESOURCE_STATE_COMMON)
    {
        // The first use in a list promotes the buffer to what it needs, without a barrier.
        buffer.state = need;
        buffer.promoted = true;
        buffer.copiedFrom = buffer.copiedTo = 0;
        return;
    }
    if (Holds(buffer.state, need))
    {
        if (need == D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
        {
            D3D12_RESOURCE_BARRIER barrier = {};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            barrier.UAV.pResource = buffer.resource.Get();
            barriers_.push_back(barrier);
        }
        return;
    }
    if (reads && buffer.promoted && (buffer.state & ~kBufferRead) == 0)
    {
        buffer.state |= need;
        return;
    }

    const D3D12_RESOURCE_STATES after = reads ? kBufferRead : need;
    Transition(buffer.resource.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, buffer.state, after);
    buffer.state = after;
    buffer.promoted = false;
    buffer.copiedFrom = buffer.copiedTo = 0;
}

// The GPU may reorder copies without a barrier between them, and there's none from COPY_DEST to itself.
void D3D12Backend::PrepareTextureCopy(Texture& texture, uint32_t subresource)
{
    const uint64_t bit = 1ull << (subresource % 64);
    if (texture.copied & bit)
    {
        const bool mixed = !texture.mixed.empty();
        const uint32_t which = mixed ? subresource : D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        Transition(texture.resource.Get(), which, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
        Transition(texture.resource.Get(), which, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
        if (!mixed)
            texture.copied = 0;
    }
    texture.copied |= bit;
}

void D3D12Backend::PrepareBufferCopy(Buffer& buffer, uint32_t offset, uint32_t size)
{
    UseBuffer(buffer, D3D12_RESOURCE_STATE_COPY_DEST);
    const uint32_t end = offset + size;
    if (buffer.copiedFrom == buffer.copiedTo)
    {
        buffer.copiedFrom = offset;
        buffer.copiedTo = end;
        return;
    }
    if (offset < buffer.copiedTo && end > buffer.copiedFrom)
    {
        ID3D12Resource* resource = buffer.resource.Get();
        Transition(resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COPY_DEST,
                   D3D12_RESOURCE_STATE_COPY_SOURCE);
        Transition(resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COPY_SOURCE,
                   D3D12_RESOURCE_STATE_COPY_DEST);
        buffer.copiedFrom = offset;
        buffer.copiedTo = end;
        return;
    }
    buffer.copiedFrom = std::min(buffer.copiedFrom, offset);
    buffer.copiedTo = std::max(buffer.copiedTo, end);
}

bool D3D12Backend::CanDrawTo(Format format)
{
    D3D12_FEATURE_DATA_FORMAT_SUPPORT support = {static_cast<DXGI_FORMAT>(format)};
    return SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) &&
           support.Support1 & D3D12_FORMAT_SUPPORT1_RENDER_TARGET;
}

TextureId D3D12Backend::CreateTexture(const TextureDesc& desc)
{
    std::unique_ptr<Texture> texture = MakeTexture(desc);
    return texture ? textures_.Add(std::move(texture)) : TextureId::None;
}

void D3D12Backend::DestroyTexture(TextureId texture)
{
    if (std::find(backBuffers_.begin(), backBuffers_.end(), texture) != backBuffers_.end())
        return;
    if (const std::unique_ptr<Texture> removed = textures_.Remove(texture))
        RetireTexture(*removed);
}

BufferId D3D12Backend::CreateBuffer(uint32_t size)
{
    std::unique_ptr<Buffer> buffer = MakeBuffer(size);
    return buffer ? buffers_.Add(std::move(buffer)) : BufferId::None;
}

void D3D12Backend::DestroyBuffer(BufferId buffer)
{
    const Buffer* found = buffers_.Find(buffer);
    if (!found || found->upload)
        return;
    RetireBuffer(*buffers_.Remove(buffer));
}

ShaderId D3D12Backend::CreateShader(Stage stage, std::span<const uint8_t> bytecode)
{
    if (bytecode.empty())
        return ShaderId::None;
    auto shader = std::make_unique<Shader>();
    shader->stage = stage;
    shader->code.assign(bytecode.begin(), bytecode.end());
    Reflect(*shader);
    return shaders_.Add(std::move(shader));
}

void D3D12Backend::DestroyShader(ShaderId shader)
{
    if (!shaders_.Remove(shader))
        return;
    lastPipeline_ = nullptr;
    for (auto it = pipelines_.begin(); it != pipelines_.end();)
    {
        const PipelineState& state = it->first.state;
        if (state.vertex == shader || state.geometry == shader || state.pixel == shader)
        {
            {
                std::unique_lock lock(pipelineMutex_);
                WaitForPipeline(it->second, lock);
            }
            Retire(std::move(it->second.object));
            it = pipelines_.erase(it);
        }
        else
            ++it;
    }
}

LayoutId D3D12Backend::CreateLayout(std::span<const LayoutElement> elements, ShaderId shader)
{
    const Shader* found = shaders_.Find(shader);
    if (!found)
        return LayoutId::None;
    for (const ShaderInput& input : found->inputs)
    {
        const auto feeds = [&](const LayoutElement& element)
        { return element.index == input.index && _stricmp(element.semantic, input.semantic.c_str()) == 0; };
        if (std::none_of(elements.begin(), elements.end(), feeds))
            return LayoutId::None;
    }

    std::vector<D3D12_INPUT_ELEMENT_DESC> layout;
    layout.reserve(elements.size());
    for (const LayoutElement& element : elements)
    {
        D3D12_INPUT_ELEMENT_DESC desc = {};
        desc.SemanticName = element.semantic;
        desc.SemanticIndex = element.index;
        desc.Format = static_cast<DXGI_FORMAT>(element.format);
        desc.InputSlot = element.stream;
        desc.AlignedByteOffset = element.offset;
        desc.InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
        layout.push_back(desc);
    }
    layouts_.push_back(std::move(layout));
    return static_cast<LayoutId>(layouts_.size());
}

// Of a volume it writes the slices from the given one to the last. Depth comes as floats, and zeroes the stencil.
void D3D12Backend::WriteTexture(TextureId texture, uint32_t slice, uint32_t level, const void* data, uint32_t rowPitch,
                                uint32_t slicePitch)
{
    Texture* found = textures_.Find(texture);
    if (!found || !data || found->desc.samples > 1 || !found->Has(slice, level))
        return;

    const bool volume = found->desc.kind == TextureKind::Volume;
    const uint32_t firstZ = volume ? slice : 0;
    const uint32_t slices = volume ? LevelSize(found->desc.depth, level) - slice : 1;
    std::array<D3D12_PLACED_SUBRESOURCE_FOOTPRINT, 2> footprints = {};
    std::array<UINT, 2> rows = {};
    std::array<UINT64, 2> rowSizes = {};
    uint64_t size = 0;
    for (uint32_t plane = 0; plane < found->planes; ++plane)
    {
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT& footprint = footprints[plane];
        device_->GetCopyableFootprints(&found->resourceDesc, found->Subresource(slice, level, plane), 1, 0, &footprint,
                                       &rows[plane], &rowSizes[plane], nullptr);
        footprint.Offset = size;
        footprint.Footprint.Depth = slices;
        size = AlignUp<uint64_t>(size + static_cast<uint64_t>(footprint.Footprint.RowPitch) * rows[plane] * slices,
                                 D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
    }
    const UploadSpace space = AllocateStaging(size, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
    if (!space.block)
        return;

    uint8_t* memory = space.block->memory + space.offset;
    const size_t pitch = footprints[0].Footprint.RowPitch;
    const size_t bytes = static_cast<size_t>(std::min<uint64_t>(rowSizes[0], rowPitch));
    for (uint32_t z = 0; z < slices; ++z)
    {
        const uint8_t* from = static_cast<const uint8_t*>(data) + static_cast<size_t>(z) * slicePitch;
        uint8_t* to = memory + static_cast<size_t>(z) * rows[0] * pitch;
        for (UINT row = 0; row < rows[0]; ++row)
            std::memcpy(to + row * pitch, from + static_cast<size_t>(row) * rowPitch, bytes);
    }
    if (found->planes > 1)
        std::memset(memory + footprints[1].Offset, 0, static_cast<size_t>(size - footprints[1].Offset));

    UseTexture(*found, D3D12_RESOURCE_STATE_COPY_DEST);
    for (uint32_t plane = 0; plane < found->planes; ++plane)
        PrepareTextureCopy(*found, found->Subresource(slice, level, plane));
    FlushBarriers();
    for (uint32_t plane = 0; plane < found->planes; ++plane)
    {
        footprints[plane].Offset += space.offset;
        const D3D12_TEXTURE_COPY_LOCATION dest =
            SubresourceLocation(*found, found->Subresource(slice, level, plane));
        const D3D12_TEXTURE_COPY_LOCATION source = BufferLocation(space.block->resource.Get(), footprints[plane]);
        Record()->CopyTextureRegion(&dest, 0, 0, firstZ, &source, nullptr);
    }
}

void D3D12Backend::WriteBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size)
{
    Buffer* found = buffers_.Find(buffer);
    if (!found || found->upload || !data || offset >= found->size)
        return;
    size = std::min(size, found->size - offset);
    if (!size)
        return;
    const UploadSpace space = AllocateStaging(size, 16);
    if (!space.block)
        return;
    std::memcpy(space.block->memory + space.offset, data, size);

    PrepareBufferCopy(*found, offset, size);
    FlushBarriers();
    Record()->CopyBufferRegion(found->resource.Get(), offset, space.block->resource.Get(), space.offset, size);
}

BufferSlice D3D12Backend::Upload(UploadKind kind, const void* data, uint32_t size)
{
    const uint32_t alignment = kind == UploadKind::Constants ? kConstantAlignment : kRawAlignment;
    if (!data || !size || size > UINT32_MAX - 2 * alignment)
        return {};
    const uint32_t padded = AlignUp(size, alignment);
    const UploadSpace space = AllocateUpload(slices_, padded, alignment);
    if (!space.block)
        return {};
    std::memcpy(space.block->memory + space.offset, data, size);
    std::memset(space.block->memory + space.offset + size, 0, padded - size);

    if (space.block->id == BufferId::None)
    {
        auto buffer = std::make_unique<Buffer>();
        buffer->resource = space.block->resource;
        buffer->address = space.block->resource->GetGPUVirtualAddress();
        buffer->size = space.block->size;
        buffer->upload = true;
        space.block->id = buffers_.Add(std::move(buffer));
    }
    return {space.block->id, space.offset, size};
}

bool D3D12Backend::ReadTexture(TextureId texture, uint32_t slice, uint32_t level, void* out, uint32_t rowPitch)
{
    Texture* found = textures_.Find(texture);
    if (!found || !out || found->desc.samples > 1 || !found->Has(slice, level))
        return false;

    const uint32_t subresource = found->Subresource(slice, level, 0);
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
    UINT rows = 0;
    UINT64 rowSize = 0;
    device_->GetCopyableFootprints(&found->resourceDesc, subresource, 1, 0, &footprint, &rows, &rowSize, nullptr);
    const uint64_t pitch = footprint.Footprint.RowPitch;
    if (!ReserveReadback(pitch * rows))
        return false;

    footprint.Footprint.Depth = 1;
    UseTexture(*found, D3D12_RESOURCE_STATE_COPY_SOURCE);
    FlushBarriers();
    const D3D12_TEXTURE_COPY_LOCATION dest = BufferLocation(readback_.Get(), footprint);
    const D3D12_TEXTURE_COPY_LOCATION source = SubresourceLocation(*found, subresource);
    const D3D12_BOX box = {0, 0, slice, footprint.Footprint.Width, footprint.Footprint.Height, slice + 1};
    Record()->CopyTextureRegion(&dest, 0, 0, 0, &source, found->desc.kind == TextureKind::Volume ? &box : nullptr);
    Flush();
    WaitFor(lastFence_);

    const D3D12_RANGE range = {0, static_cast<SIZE_T>(pitch * rows)};
    void* memory = nullptr;
    if (FAILED(device_->GetDeviceRemovedReason()) || FAILED(readback_->Map(0, &range, &memory)))
        return false;
    const size_t bytes = static_cast<size_t>(std::min<uint64_t>(rowSize, rowPitch));
    for (UINT row = 0; row < rows; ++row)
    {
        std::memcpy(static_cast<uint8_t*>(out) + static_cast<size_t>(row) * rowPitch,
                    static_cast<const uint8_t*>(memory) + row * pitch, bytes);
    }
    const D3D12_RANGE nothing = {};
    readback_->Unmap(0, &nothing);
    return true;
}

bool D3D12Backend::ReadBuffer(BufferId buffer, uint32_t offset, void* out, uint32_t size)
{
    Buffer* found = buffers_.Find(buffer);
    if (!found || !out || offset > found->size || size > found->size - offset)
        return false;
    if (!size)
        return true;
    if (!ReserveReadback(size))
        return false;

    UseBuffer(*found, D3D12_RESOURCE_STATE_COPY_SOURCE);
    FlushBarriers();
    Record()->CopyBufferRegion(readback_.Get(), 0, found->resource.Get(), offset, size);
    Flush();
    WaitFor(lastFence_);

    const D3D12_RANGE range = {0, size};
    void* memory = nullptr;
    if (FAILED(device_->GetDeviceRemovedReason()) || FAILED(readback_->Map(0, &range, &memory)))
        return false;
    std::memcpy(out, memory, size);
    const D3D12_RANGE nothing = {};
    readback_->Unmap(0, &nothing);
    return true;
}

ReadId D3D12Backend::BeginReadTexture(TextureId texture)
{
    Texture* found = textures_.Find(texture);
    if (!found || found->desc.kind != TextureKind::Flat || found->desc.samples > 1 ||
        found->desc.format == kDepthFormat)
        return ReadId::None;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
    UINT rows = 0;
    UINT64 rowSize = 0;
    device_->GetCopyableFootprints(&found->resourceDesc, 0, 1, 0, &footprint, &rows, &rowSize, nullptr);
    auto read = std::make_unique<PendingRead>();
    read->pitch = footprint.Footprint.RowPitch;
    read->rowSize = rowSize;
    read->rows = rows;
    read->memory = CreateBufferResource(D3D12_HEAP_TYPE_READBACK, read->pitch * rows);
    if (!read->memory)
        return ReadId::None;

    UseTexture(*found, D3D12_RESOURCE_STATE_COPY_SOURCE);
    FlushBarriers();
    const D3D12_TEXTURE_COPY_LOCATION dest = BufferLocation(read->memory.Get(), footprint);
    const D3D12_TEXTURE_COPY_LOCATION source = SubresourceLocation(*found, 0);
    Record()->CopyTextureRegion(&dest, 0, 0, 0, &source, nullptr);
    read->fence = nextFence_;
    return reads_.Add(std::move(read));
}

ReadId D3D12Backend::BeginReadBuffer(BufferId buffer, uint32_t offset, uint32_t size)
{
    Buffer* found = buffers_.Find(buffer);
    if (!found || !size || offset > found->size || size > found->size - offset)
        return ReadId::None;
    auto read = std::make_unique<PendingRead>();
    read->pitch = size;
    read->rowSize = size;
    read->rows = 1;
    read->memory = CreateBufferResource(D3D12_HEAP_TYPE_READBACK, size);
    if (!read->memory)
        return ReadId::None;

    UseBuffer(*found, D3D12_RESOURCE_STATE_COPY_SOURCE);
    FlushBarriers();
    Record()->CopyBufferRegion(read->memory.Get(), 0, found->resource.Get(), offset, size);
    read->fence = nextFence_;
    return reads_.Add(std::move(read));
}

ReadState D3D12Backend::FinishRead(ReadId read, bool wait, void* out, uint32_t rowPitch)
{
    PendingRead* pending = reads_.Find(read);
    if (!pending)
        return ReadState::Failed;
    if (!IsComplete(pending->fence))
    {
        if (!wait)
            return ReadState::Pending;
        if (pending->fence > lastFence_)
            Flush();
        WaitFor(pending->fence);
    }

    const D3D12_RANGE range = {0, static_cast<SIZE_T>(pending->pitch * pending->rows)};
    void* memory = nullptr;
    const bool mapped =
        SUCCEEDED(device_->GetDeviceRemovedReason()) && SUCCEEDED(pending->memory->Map(0, &range, &memory));
    if (mapped)
    {
        for (uint32_t row = 0; row < pending->rows; ++row)
        {
            std::memcpy(static_cast<uint8_t*>(out) + static_cast<size_t>(row) * rowPitch,
                        static_cast<const uint8_t*>(memory) + row * pending->pitch,
                        static_cast<size_t>(pending->rowSize));
        }
        const D3D12_RANGE nothing = {};
        pending->memory->Unmap(0, &nothing);
    }
    reads_.Remove(read);
    return mapped ? ReadState::Done : ReadState::Failed;
}

void D3D12Backend::DropRead(ReadId read)
{
    if (PendingRead* const pending = reads_.Find(read))
    {
        Retire(std::move(pending->memory));
        reads_.Remove(read);
    }
}

// A copy of the texture as it is before the current draw, ready for shaders.
Texture* D3D12Backend::RefreshShadow(Texture& texture)
{
    if (texture.shadow && texture.shadowDraw == drawSerial_)
        return texture.shadow.get();
    if (!texture.shadow)
        texture.shadow = MakeTexture(texture.desc);
    if (!texture.shadow)
        return nullptr;
    texture.shadowDraw = drawSerial_;

    Texture& shadow = *texture.shadow;
    UseTexture(texture, D3D12_RESOURCE_STATE_COPY_SOURCE);
    UseTexture(shadow, D3D12_RESOURCE_STATE_COPY_DEST);
    FlushBarriers();
    Record()->CopyResource(shadow.resource.Get(), texture.resource.Get());
    UseTexture(shadow, kShaderRead);
    return &shadow;
}

void D3D12Backend::CopyTexture(TextureId dest, uint32_t destSlice, uint32_t destLevel, uint32_t destX, uint32_t destY,
                               TextureId source, uint32_t sourceSlice, uint32_t sourceLevel, const Rect& rect)
{
    Texture* to = textures_.Find(dest);
    Texture* from = textures_.Find(source);
    if (!to || !from || !to->Has(destSlice, destLevel) || !from->Has(sourceSlice, sourceLevel) ||
        to->desc.format != from->desc.format || to->desc.samples != from->desc.samples)
        return;

    const uint32_t destWidth = LevelSize(to->desc.width, destLevel);
    const uint32_t destHeight = LevelSize(to->desc.height, destLevel);
    const uint32_t sourceWidth = LevelSize(from->desc.width, sourceLevel);
    const uint32_t sourceHeight = LevelSize(from->desc.height, sourceLevel);
    if (rect.left < 0 || rect.top < 0 || destX >= destWidth || destY >= destHeight)
        return;
    const auto left = static_cast<uint32_t>(rect.left);
    const auto top = static_cast<uint32_t>(rect.top);
    const uint32_t right = std::min(static_cast<uint32_t>(std::max(rect.right, 0)), sourceWidth);
    const uint32_t bottom = std::min(static_cast<uint32_t>(std::max(rect.bottom, 0)), sourceHeight);
    if (left >= right || top >= bottom)
        return;

    const bool fromVolume = from->desc.kind == TextureKind::Volume;
    D3D12_BOX box = {left, top, fromVolume ? sourceSlice : 0, left + std::min(right - left, destWidth - destX),
                     top + std::min(bottom - top, destHeight - destY), fromVolume ? sourceSlice + 1 : 1};
    const bool wholeSource = !box.left && !box.top && box.right == sourceWidth && box.bottom == sourceHeight;
    const bool wholeDest = !destX && !destY && box.right - box.left == destWidth && box.bottom - box.top == destHeight;
    if ((to->desc.samples > 1 || to->desc.format == kDepthFormat) && !(wholeSource && wholeDest))
        return; // Direct3D can't copy part of these
    if (IsBlockCompressed(to->desc.format))
    {
        box.right = AlignUp(box.right, 4u);
        box.bottom = AlignUp(box.bottom, 4u);
    }

    // A subresource can't be both sides of a copy, which for a volume goes for all the slices of a level.
    if (to == from && to->Subresource(destSlice, destLevel, 0) == from->Subresource(sourceSlice, sourceLevel, 0))
    {
        ++drawSerial_;
        from = RefreshShadow(*from);
        if (!from)
            return;
    }

    const uint32_t destZ = to->desc.kind == TextureKind::Volume ? destSlice : 0;
    if (to != from)
    {
        UseTexture(*from, D3D12_RESOURCE_STATE_COPY_SOURCE);
        UseTexture(*to, D3D12_RESOURCE_STATE_COPY_DEST);
    }
    for (uint32_t plane = 0; plane < to->planes; ++plane)
    {
        const uint32_t subresource = to->Subresource(destSlice, destLevel, plane);
        if (to == from)
        {
            UseSubresource(*from, from->Subresource(sourceSlice, sourceLevel, plane), D3D12_RESOURCE_STATE_COPY_SOURCE);
            UseSubresource(*to, subresource, D3D12_RESOURCE_STATE_COPY_DEST);
        }
        PrepareTextureCopy(*to, subresource);
    }
    FlushBarriers();
    for (uint32_t plane = 0; plane < to->planes; ++plane)
    {
        const D3D12_TEXTURE_COPY_LOCATION destPlace =
            SubresourceLocation(*to, to->Subresource(destSlice, destLevel, plane));
        const D3D12_TEXTURE_COPY_LOCATION sourcePlace =
            SubresourceLocation(*from, from->Subresource(sourceSlice, sourceLevel, plane));
        Record()->CopyTextureRegion(&destPlace, destX, destY, destZ, &sourcePlace,
                                    wholeSource && !fromVolume ? nullptr : &box);
    }
}

void D3D12Backend::ResolveTexture(TextureId dest, TextureId source)
{
    Texture* to = textures_.Find(dest);
    Texture* from = textures_.Find(source);
    if (!to || !from || to == from || to->desc.samples > 1 || from->desc.samples <= 1 ||
        from->desc.format == kDepthFormat || to->desc.format != from->desc.format)
        return;
    UseTexture(*from, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
    UseTexture(*to, D3D12_RESOURCE_STATE_RESOLVE_DEST);
    FlushBarriers();
    Record()->ResolveSubresource(to->resource.Get(), 0, from->resource.Get(), 0,
                                 static_cast<DXGI_FORMAT>(from->desc.format));
}

void D3D12Backend::ClearColor(TextureId target, const float (&color)[4])
{
    Texture* found = textures_.Find(target);
    if (!found || !found->target.serial || found->desc.format == kDepthFormat)
        return;
    UseTexture(*found, D3D12_RESOURCE_STATE_RENDER_TARGET);
    FlushBarriers();
    Record()->ClearRenderTargetView(found->target.handle, color, 0, nullptr);
}

void D3D12Backend::ClearDepth(TextureId target, bool clearDepth, bool clearStencil, float depth, uint8_t stencil)
{
    Texture* found = textures_.Find(target);
    if (!found || !found->target.serial || found->desc.format != kDepthFormat || (!clearDepth && !clearStencil))
        return;
    D3D12_CLEAR_FLAGS flags = clearDepth ? D3D12_CLEAR_FLAG_DEPTH : D3D12_CLEAR_FLAG_STENCIL;
    if (clearDepth && clearStencil)
        flags |= D3D12_CLEAR_FLAG_STENCIL;
    UseTexture(*found, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    FlushBarriers();
    Record()->ClearDepthStencilView(found->target.handle, flags, depth, stencil, 0, nullptr);
}

View D3D12Backend::ViewOf(Texture& texture, ViewKind kind, uint32_t firstLevel)
{
    firstLevel = std::min(firstLevel, texture.desc.levels - 1);
    for (const ShaderView& view : texture.views)
    {
        if (view.kind == kind && view.firstLevel == firstLevel)
            return view.view;
    }
    const View view = resourceViews_.Allocate();
    if (view.serial)
    {
        const D3D12_SHADER_RESOURCE_VIEW_DESC desc =
            ShaderViewDesc(texture.desc.format, kind, firstLevel, texture.desc.levels - firstLevel, texture.layers);
        device_->CreateShaderResourceView(texture.resource.Get(), &desc, view.handle);
        texture.views.push_back({kind, firstLevel, view});
    }
    return view;
}

// Null with *isComing when it's still being made.
ID3D12PipelineState* D3D12Backend::FindPipeline(const DrawCall& draw, ShaderId pixel, bool* isComing)
{
    PipelineKey key = {draw.pipeline, static_cast<uint32_t>(StripCut(draw))};
    key.state.pixel = pixel;
    *isComing = false;
    if (lastPipeline_ && BytesEqual<PipelineKey>()(lastPipeline_->first, key))
        return lastPipeline_->second.object.Get();
    const auto [found, added] = pipelines_.try_emplace(key);
    Pipeline& pipeline = found->second;
    {
        std::unique_lock lock(pipelineMutex_);
        if (added)
        {
            const bool isReplaceable = draw.generalPixel != ShaderId::None && draw.generalPixel != pixel;
            PipelineJob job{&pipeline, key, {}, {}, isReplaceable};
            if (FillPipelineJob(&job))
                QueuePipeline(std::move(job));
            else
                pipeline.ready = true;
        }
        if (draw.waits)
            WaitForPipeline(pipeline, lock);
        if (!pipeline.ready)
        {
            *isComing = true;
            return nullptr;
        }
    }
    lastPipeline_ = &*found;
    return pipeline.object.Get();
}

// Those that nothing can be drawn without come first: the loading screen waits for them.
void D3D12Backend::QueuePipeline(PipelineJob job)
{
    const auto place = job.isReplaceable ? pipelineJobs_.end()
                                         : std::find_if(pipelineJobs_.begin(), pipelineJobs_.end(),
                                                        [](const PipelineJob& other) { return other.isReplaceable; });
    pipelineJobs_.insert(place, std::move(job));
    StartPipelineWorkers();
    pipelineQueued_.notify_one();
}

// Two processors are left for the game's thread and Direct3D's.
void D3D12Backend::StartPipelineWorkers()
{
    if (!pipelineWorkers_.empty())
        return;
    const uint32_t count = std::clamp(std::max(std::thread::hardware_concurrency(), 3u) - 2, 1u, kMostPipelineWorkers);
    for (uint32_t i = 0; i < count; ++i)
    {
        pipelineWorkers_.emplace_back([this] { PipelineWorker(); });
        ::SetThreadPriority(pipelineWorkers_.back().native_handle(), THREAD_PRIORITY_BELOW_NORMAL);
    }
}

void D3D12Backend::WarmPixelShaders(ShaderId vertex, std::span<const std::span<const uint8_t>> pixels,
                                    uint32_t firstCount)
{
    const Shader* const shader = shaders_.Find(vertex);
    if (!shader)
        return;
    const std::lock_guard lock(pipelineMutex_);
    if (!warmPixels_.empty())
        return;
    warmVertex_ = *shader;
    warmPixels_.assign(pixels.begin(), pixels.end());
    warmFirst_ = firstCount;
    warmNext_ = 0;
    StartPipelineWorkers();
    pipelineQueued_.notify_all();
}

bool D3D12Backend::CanWarm() const
{
    return warmNext_ < warmPixels_.size() && (warmNext_ < warmFirst_ || warming_ < kMostWarmersInGame);
}

// The driver keeps what it made of the shader, whatever state it's drawn with later, so the pipeline itself can go.
void D3D12Backend::WarmPixelShader(std::span<const uint8_t> pixel) const
{
    std::vector<D3D12_INPUT_ELEMENT_DESC> layout;
    for (const ShaderInput& input : warmVertex_.inputs)
        layout.push_back({input.semantic.c_str(), input.index, DXGI_FORMAT_R32G32B32A32_FLOAT, 0,
                          D3D12_APPEND_ALIGNED_ELEMENT, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0});
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
    desc.pRootSignature = rootSignature_.Get();
    desc.VS = {warmVertex_.code.data(), warmVertex_.code.size()};
    desc.PS = {pixel.data(), pixel.size()};
    desc.InputLayout = {layout.data(), static_cast<UINT>(layout.size())};
    desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    desc.SampleMask = UINT32_MAX;
    desc.SampleDesc.Count = 1;
    desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    desc.RasterizerState.DepthClipEnable = TRUE;
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    desc.NumRenderTargets = 1;
    desc.RTVFormats[0] = static_cast<DXGI_FORMAT>(kBackBufferFormat);
    ComPtr<ID3D12PipelineState> pipeline;
    device_->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipeline));
}

// Makes it here when no worker has got to it yet.
void D3D12Backend::WaitForPipeline(Pipeline& pipeline, std::unique_lock<std::mutex>& lock)
{
    const auto queued = std::find_if(pipelineJobs_.begin(), pipelineJobs_.end(),
                                     [&](const PipelineJob& job) { return job.pipeline == &pipeline; });
    if (queued == pipelineJobs_.end())
    {
        pipelineReady_.wait(lock, [&] { return pipeline.ready; });
        return;
    }
    const PipelineJob job = std::move(*queued);
    pipelineJobs_.erase(queued);
    lock.unlock();
    ComPtr<ID3D12PipelineState> made = MakePipeline(job);
    lock.lock();
    pipeline.object = std::move(made);
    pipeline.ready = true;
}

void D3D12Backend::PipelineWorker()
{
    std::unique_lock lock(pipelineMutex_);
    for (;;)
    {
        pipelineQueued_.wait(lock, [&] { return pipelinesEnd_ || !pipelineJobs_.empty() || CanWarm(); });
        if (pipelinesEnd_)
            return;
        if (pipelineJobs_.empty())
        {
            const std::span<const uint8_t> pixel = warmPixels_[warmNext_++];
            ++warming_;
            lock.unlock();
            WarmPixelShader(pixel);
            lock.lock();
            --warming_;
            continue;
        }
        const PipelineJob job = std::move(pipelineJobs_.front());
        pipelineJobs_.pop_front();
        lock.unlock();
        ComPtr<ID3D12PipelineState> made = MakePipeline(job);
        lock.lock();
        job.pipeline->object = std::move(made);
        job.pipeline->ready = true;
        pipelineReady_.notify_all();
    }
}

bool D3D12Backend::FillPipelineJob(PipelineJob* job) const
{
    const PipelineState& state = job->key.state;
    const ShaderId ids[kStageCount] = {state.vertex, state.geometry, state.pixel};
    for (uint32_t i = 0; i < kStageCount; ++i)
    {
        const Shader* const shader = shaders_.Find(ids[i]);
        if (shader)
            job->code[i] = shader->code;
        else if (ids[i] != ShaderId::None || i == static_cast<uint32_t>(Stage::Vertex))
            return false;
    }
    const size_t layout = static_cast<size_t>(state.layout);
    if (layout > layouts_.size())
        return false;
    if (layout)
        job->layout = layouts_[layout - 1];
    return true;
}

ComPtr<ID3D12PipelineState> D3D12Backend::MakePipeline(const PipelineJob& job) const
{
    const PipelineState& state = job.key.state;
    const auto codeOf = [&](Stage stage) -> D3D12_SHADER_BYTECODE
    {
        const std::vector<uint8_t>& code = job.code[static_cast<uint32_t>(stage)];
        return {code.empty() ? nullptr : code.data(), code.size()};
    };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
    desc.pRootSignature = rootSignature_.Get();
    desc.VS = codeOf(Stage::Vertex);
    desc.GS = codeOf(Stage::Geometry);
    desc.PS = codeOf(Stage::Pixel);
    if (!job.layout.empty())
        desc.InputLayout = {job.layout.data(), static_cast<UINT>(job.layout.size())};

    desc.BlendState.AlphaToCoverageEnable = state.alphaToCoverage ? TRUE : FALSE;
    desc.BlendState.IndependentBlendEnable = TRUE;
    for (uint32_t i = 0; i < std::size(desc.BlendState.RenderTarget); ++i)
        desc.BlendState.RenderTarget[i] = BlendDesc(i < kMaxTargets ? state.blend[i] : BlendTarget{});
    for (uint32_t i = 0; i < kMaxTargets; ++i)
    {
        desc.RTVFormats[i] = static_cast<DXGI_FORMAT>(state.targets[i]);
        if (state.targets[i])
            desc.NumRenderTargets = i + 1;
    }
    desc.DSVFormat = static_cast<DXGI_FORMAT>(state.depthTarget);
    desc.DepthStencilState = DepthStencilDesc(state);
    desc.SampleMask = UINT32_MAX;
    desc.SampleDesc.Count = std::max(1u, state.samples);

    desc.RasterizerState.FillMode = static_cast<D3D12_FILL_MODE>(state.fill);
    desc.RasterizerState.CullMode = static_cast<D3D12_CULL_MODE>(state.cull);
    desc.RasterizerState.DepthBias = state.depthBias;
    desc.RasterizerState.SlopeScaledDepthBias = state.slopeDepthBias;
    desc.RasterizerState.DepthClipEnable = TRUE;
    desc.RasterizerState.MultisampleEnable = state.samples > 1 ? TRUE : FALSE;
    desc.PrimitiveTopologyType = TopologyType(state.topology);
    desc.IBStripCutValue = static_cast<D3D12_INDEX_BUFFER_STRIP_CUT_VALUE>(job.key.stripCut);

    ComPtr<ID3D12PipelineState> pipeline;
    if (FAILED(device_->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipeline))))
        return nullptr;
    return pipeline;
}

// Makes room for the most a draw can take, twice as it may have to skip the end of the ring.
void D3D12Backend::ReserveDescriptors()
{
    while (ringHead_ - ringTail_ + 2 * kMaxDrawDescriptors > kRingSize)
    {
        if (ringMarks_.empty())
            Flush();
        if (ringMarks_.empty())
            return;
        WaitFor(ringMarks_.front().fence);
        ReclaimRing();
    }
}

uint32_t D3D12Backend::AllocateDescriptors(uint32_t count)
{
    const uint32_t left = kRingSize - static_cast<uint32_t>(ringHead_ % kRingSize);
    if (count > left)
        ringHead_ += left;
    const uint32_t index = kRingStart + static_cast<uint32_t>(ringHead_ % kRingSize);
    ringHead_ += count;
    return index;
}

D3D12_CPU_DESCRIPTOR_HANDLE D3D12Backend::CpuDescriptor(uint32_t index) const
{
    return {descriptorCpu_.ptr + static_cast<SIZE_T>(index) * descriptorStep_};
}

D3D12_GPU_DESCRIPTOR_HANDLE D3D12Backend::GpuDescriptor(uint32_t index) const
{
    return {descriptorGpu_.ptr + static_cast<UINT64>(index) * descriptorStep_};
}

void D3D12Backend::QueueDescriptorCopy(uint32_t index, D3D12_CPU_DESCRIPTOR_HANDLE source)
{
    copyDest_[copyCount_] = CpuDescriptor(index);
    copySource_[copyCount_] = source;
    ++copyCount_;
}

SamplerKey D3D12Backend::MakeSamplerKey(const DrawCall& draw, Stage stage, const Shader* shader) const
{
    SamplerKey key;
    key.states.fill(DefaultSampler());
    uint32_t used = shader ? shader->samplers : 0;
    for (const SamplerBinding& binding : draw.samplers)
    {
        if (binding.stage != stage || binding.slot >= kMaxSamplerSlot)
            continue;
        key.states[binding.slot] = binding.state;
        key.states[binding.slot].unused = 0;
        used |= 1u << binding.slot;
    }
    const bool all = bindingTier_ == D3D12_RESOURCE_BINDING_TIER_1;
    key.count = all ? kMaxSamplerSlot : std::max(1u, static_cast<uint32_t>(std::bit_width(used)));
    return key;
}

// Only between draws, since it may have to submit to get a heap back.
void D3D12Backend::SwitchSamplerHeap()
{
    samplerHeaps_.push_back({UseFence(), samplerHeap_});
    ComPtr<ID3D12DescriptorHeap> heap;
    if (!IsComplete(samplerHeaps_.front().fence))
        heap = CreateVisibleHeap(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, kSamplerHeapSize);
    if (!heap)
    {
        if (samplerHeaps_.front().fence > lastFence_)
            Flush();
        WaitFor(samplerHeaps_.front().fence);
        heap = std::move(samplerHeaps_.front().heap);
        samplerHeaps_.pop_front();
    }
    samplerHeap_ = std::move(heap);
    samplersUsed_ = 0;
    samplerTables_.clear();
    SetHeaps();
}

D3D12_GPU_DESCRIPTOR_HANDLE D3D12Backend::FindSamplers(const SamplerKey& key)
{
    const auto found = samplerTables_.find(key);
    if (found != samplerTables_.end())
        return found->second;

    D3D12_CPU_DESCRIPTOR_HANDLE cpu = samplerHeap_->GetCPUDescriptorHandleForHeapStart();
    cpu.ptr += static_cast<SIZE_T>(samplersUsed_) * samplerStep_;
    for (uint32_t i = 0; i < key.count; ++i, cpu.ptr += samplerStep_)
    {
        const D3D12_SAMPLER_DESC desc = SamplerDesc(key.states[i]);
        device_->CreateSampler(&desc, cpu);
    }
    D3D12_GPU_DESCRIPTOR_HANDLE gpu = samplerHeap_->GetGPUDescriptorHandleForHeapStart();
    gpu.ptr += static_cast<UINT64>(samplersUsed_) * samplerStep_;
    samplersUsed_ += key.count;
    samplerTables_.emplace(key, gpu);
    return gpu;
}

void D3D12Backend::BindSamplers(const DrawCall& draw, const Shader* vertex, const Shader* pixel)
{
    const SamplerKey keys[] = {MakeSamplerKey(draw, Stage::Vertex, vertex), MakeSamplerKey(draw, Stage::Pixel, pixel)};
    const auto isBound = [](const SamplerTable& table, const SamplerKey& key)
    { return table.set && BytesEqual<SamplerKey>()(table.key, key); };
    if (isBound(bound_.tables.vertexSamplers, keys[0]) && isBound(bound_.tables.pixelSamplers, keys[1]))
        return;

    if (samplersUsed_ + 2 * kMaxSamplerSlot > kSamplerHeapSize &&
        (!samplerTables_.contains(keys[0]) || !samplerTables_.contains(keys[1])))
        SwitchSamplerHeap();

    const auto bind = [&](UINT parameter, SamplerTable& table, const SamplerKey& key)
    {
        if (isBound(table, key))
            return;
        table = {true, key, FindSamplers(key)};
        list_->SetGraphicsRootDescriptorTable(parameter, table.handle);
    };
    bind(kRootVertexSamplers, bound_.tables.vertexSamplers, keys[0]);
    bind(kRootPixelSamplers, bound_.tables.pixelSamplers, keys[1]);
}

// The buffer to read a slice from: a copy if the draw also writes the buffer, and null if there's nothing to read.
Buffer* D3D12Backend::PrepareRead(const BufferSlice& slice, D3D12_RESOURCE_STATES need, uint32_t* size)
{
    Buffer* buffer = buffers_.Find(slice.buffer);
    *size = buffer && slice.offset < buffer->size ? std::min(slice.size, buffer->size - slice.offset) : 0;
    if (!*size)
        return nullptr;
    if (buffer->memoryDraw != drawSerial_)
    {
        UseBuffer(*buffer, need);
        return buffer;
    }

    if (!buffer->shadow)
        buffer->shadow = MakeBuffer(buffer->size);
    if (!buffer->shadow)
        return nullptr;
    Buffer& shadow = *buffer->shadow;
    UseBuffer(*buffer, D3D12_RESOURCE_STATE_COPY_SOURCE);
    PrepareBufferCopy(shadow, slice.offset, *size);
    FlushBarriers();
    Record()->CopyBufferRegion(shadow.resource.Get(), slice.offset, buffer->resource.Get(), slice.offset, *size);
    UseBuffer(shadow, need);
    return &shadow;
}

void D3D12Backend::FillNulls(TextureViews& views, const Shader& shader) const
{
    for (uint64_t left = shader.textures; left; left &= left - 1)
    {
        const auto slot = static_cast<uint32_t>(std::countr_zero(left));
        if (!views.Has(slot))
            views.Set(slot, nullViews_[static_cast<size_t>(shader.views[slot])]);
    }
}

void D3D12Backend::BindTextures(UINT parameter, const TextureViews& views, TextureTable& bound)
{
    const bool all = bindingTier_ == D3D12_RESOURCE_BINDING_TIER_1;
    const uint32_t count = views.count && all ? kMaxTextureSlot : views.count;
    bool same = bound.set && bound.count == count;
    for (uint32_t i = 0; same && i < count; ++i)
        same = bound.serials[i] == views.SerialAt(i);
    if (same)
        return;

    uint32_t index = kNullTextureTable;
    if (count)
        index = AllocateDescriptors(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        bound.serials[i] = views.SerialAt(i);
        if (views.Has(i))
            QueueDescriptorCopy(index + i, views.views[i].handle);
        else if (all)
            QueueDescriptorCopy(index + i, nullViews_[static_cast<size_t>(ViewKind::Flat)].handle);
    }
    bound.set = true;
    bound.count = count;
    list_->SetGraphicsRootDescriptorTable(parameter, GpuDescriptor(index));
}

// None for what won't be read again, which is all that's in an upload block, and for a buffer read in too many parts.
View D3D12Backend::RawViewOf(const RawView& wanted)
{
    constexpr size_t kMostParts = 32;
    Buffer& buffer = *wanted.buffer;
    if (buffer.upload)
        return {};
    for (const Buffer::RawPart& part : buffer.rawParts)
    {
        if (part.offset == wanted.offset && part.size == wanted.size)
            return part.view;
    }
    if (buffer.rawParts.size() >= kMostParts)
        return {};
    const View view = resourceViews_.Allocate();
    if (view.serial)
    {
        const D3D12_SHADER_RESOURCE_VIEW_DESC desc = RawReadDesc(wanted.offset, wanted.size);
        device_->CreateShaderResourceView(wanted.resource, &desc, view.handle);
        buffer.rawParts.push_back({wanted.offset, wanted.size, view});
    }
    return view;
}

// forced are the slots the hardware wants filled whenever there's a table at all.
template <uint32_t Slots>
void D3D12Backend::BindRaw(UINT parameter, RawTable<Slots>& wanted, uint64_t forced, uint32_t nullTable,
                           RawTable<Slots>& bound)
{
    wanted.set = true;
    if (wanted.filled)
        wanted.filled |= forced;
    if (wanted.Matches(bound))
        return;
    bound.Take(wanted);

    const bool writes = parameter == kRootVertexMemory;
    const auto count = static_cast<uint32_t>(std::bit_width(wanted.filled));
    const uint32_t index = count ? AllocateDescriptors(count) : nullTable;
    for (uint64_t left = wanted.filled; left; left &= left - 1)
    {
        const auto slot = static_cast<uint32_t>(std::countr_zero(left));
        if (!(wanted.viewed >> slot & 1))
        {
            QueueDescriptorCopy(index + slot, writes ? nullMemory_.handle : nullRaw_.handle);
            continue;
        }
        const RawView& view = wanted.views[slot];
        if (writes)
        {
            const D3D12_UNORDERED_ACCESS_VIEW_DESC desc = RawWriteDesc(view.offset, view.size);
            device_->CreateUnorderedAccessView(view.resource, nullptr, &desc, CpuDescriptor(index + slot));
        }
        else if (const View made = RawViewOf(view); made.serial)
            QueueDescriptorCopy(index + slot, made.handle);
        else
        {
            const D3D12_SHADER_RESOURCE_VIEW_DESC desc = RawReadDesc(view.offset, view.size);
            device_->CreateShaderResourceView(view.resource, &desc, CpuDescriptor(index + slot));
        }
    }
    list_->SetGraphicsRootDescriptorTable(parameter, GpuDescriptor(index));
}

void D3D12Backend::Draw(const DrawCall& draw)
{
    const PipelineState& state = draw.pipeline;
    const bool indexed = draw.indices.buffer != BufferId::None;
    if (!draw.count || draw.scissor.left >= draw.scissor.right || draw.scissor.top >= draw.scissor.bottom ||
        (indexed && !buffers_.Find(draw.indices.buffer)))
        return;
    bool isComing = false;
    ShaderId pixelId = state.pixel;
    ID3D12PipelineState* pipeline = FindPipeline(draw, pixelId, &isComing);
    if (isComing && draw.generalPixel != ShaderId::None)
    {
        pixelId = draw.generalPixel;
        pipeline = FindPipeline(draw, pixelId, &isComing);
    }
    if (isComing)
        ++drawsLeftOut_;
    if (!pipeline)
        return;
    const Shader* vertex = shaders_.Find(state.vertex);
    const Shader* pixel = shaders_.Find(pixelId);

    // These may submit the list, so they come before anything of this draw is in it.
    ReserveDescriptors();
    BindSamplers(draw, vertex, pixel);
    ++drawSerial_;
    copyCount_ = 0;

    uint32_t targetCount = 0;
    std::array<Texture*, kMaxTargets> targets{};
    for (uint32_t i = 0; i < kMaxTargets; ++i)
    {
        if (!state.targets[i])
            continue;
        targetCount = i + 1;
        Texture* target = textures_.Find(draw.targets[i]);
        if (target && target->target.serial && target->desc.format != kDepthFormat)
        {
            targets[i] = target;
            target->targetDraw = drawSerial_;
        }
    }
    Texture* depth = state.depthTarget ? textures_.Find(draw.depthTarget) : nullptr;
    if (depth && (!depth->target.serial || depth->desc.format != kDepthFormat))
        depth = nullptr;
    if (depth)
        depth->targetDraw = drawSerial_;
    const bool depthWritten = WritesDepthOrStencil(state);
    for (const RawBinding& binding : draw.memory)
    {
        Buffer* buffer = buffers_.Find(binding.slice.buffer);
        if (buffer && !buffer->upload)
            buffer->memoryDraw = drawSerial_;
    }

    TextureViews vertexViews;
    TextureViews pixelViews;
    bool depthRead = false;
    for (const TextureBinding& binding : draw.textures)
    {
        const auto kind = static_cast<uint32_t>(binding.view);
        if (binding.slot >= kMaxTextureSlot || kind >= kViewKindCount || binding.stage == Stage::Geometry ||
            (binding.stage == Stage::Pixel && !pixel))
            continue;
        Texture* texture = textures_.Find(binding.texture);
        if (texture && !Fits(texture->desc, binding.view))
            texture = nullptr;
        if (texture && texture->targetDraw == drawSerial_)
        {
            if (texture != depth || depthWritten)
                texture = RefreshShadow(*texture);
            else
                depthRead = true;
        }
        else if (texture)
            UseTexture(*texture, kShaderRead);
        const View view = texture ? ViewOf(*texture, binding.view, binding.firstLevel) : View{};
        (binding.stage == Stage::Vertex ? vertexViews : pixelViews)
            .Set(binding.slot, view.serial ? view : nullViews_[kind]);
    }
    FillNulls(vertexViews, *vertex);
    if (pixel)
        FillNulls(pixelViews, *pixel);

    // Everything read goes before the buffers written change state, as reads of those are copied first.
    std::array<D3D12_VERTEX_BUFFER_VIEW, kMaxVertexBuffers> vertexBuffers{};
    for (uint32_t i = 0; i < kMaxVertexBuffers; ++i)
    {
        const VertexBufferBinding& binding = draw.vertexBuffers[i];
        uint32_t size = 0;
        if (const Buffer* buffer = PrepareRead(binding.slice, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, &size))
            vertexBuffers[i] = {buffer->address + binding.slice.offset, size, binding.stride};
    }
    D3D12_INDEX_BUFFER_VIEW indices = {};
    if (indexed)
    {
        uint32_t size = 0;
        if (const Buffer* buffer = PrepareRead(draw.indices, D3D12_RESOURCE_STATE_INDEX_BUFFER, &size))
            indices.BufferLocation = buffer->address + draw.indices.offset;
        indices.SizeInBytes = size;
        indices.Format = draw.indexSize == 4 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT;
    }

    const bool stages[kStageCount] = {true, state.geometry != ShaderId::None, pixel != nullptr};
    std::array<D3D12_GPU_VIRTUAL_ADDRESS, kStageCount * kConstantSlots> constants{};
    for (uint32_t i = 0; i < constants.size(); ++i)
    {
        if (!stages[i / kConstantSlots])
            continue;
        const BufferSlice& slice = draw.constants[i / kConstantSlots][i % kConstantSlots];
        uint32_t size = 0;
        const Buffer* buffer = PrepareRead(slice, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, &size);
        constants[i] = buffer ? buffer->address + slice.offset : zeros_->GetGPUVirtualAddress();
    }

    RawTable<kRawSlots> raw;
    raw.filled = vertex->raw;
    for (const RawBinding& binding : draw.raw)
    {
        if (binding.slot < kFirstRawSlot || binding.slot >= kMaxRawSlot)
            continue;
        const uint32_t slot = binding.slot - kFirstRawSlot;
        raw.filled |= 1ull << slot;
        uint32_t size = 0;
        if (Buffer* buffer = PrepareRead(binding.slice, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, &size))
            raw.Set(slot, {buffer->resource.Get(), buffer, binding.slice.offset, size});
    }

    const uint64_t memoryMask = (1ull << memorySlots_) - 1;
    RawTable<kMemorySlots> memory;
    memory.filled = vertex->memory & memoryMask;
    for (const RawBinding& binding : draw.memory)
    {
        if (binding.slot < kFirstMemorySlot || binding.slot - kFirstMemorySlot >= memorySlots_)
            continue;
        const uint32_t slot = binding.slot - kFirstMemorySlot;
        memory.filled |= 1ull << slot;
        Buffer* buffer = buffers_.Find(binding.slice.buffer);
        if (!buffer || buffer->upload || !binding.slice.size || binding.slice.offset >= buffer->size)
            continue;
        if (buffer->barrierDraw != drawSerial_)
        {
            buffer->barrierDraw = drawSerial_;
            UseBuffer(*buffer, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        }
        memory.Set(slot, {buffer->resource.Get(), buffer, binding.slice.offset,
                          std::min(binding.slice.size, buffer->size - binding.slice.offset)});
    }

    std::array<D3D12_CPU_DESCRIPTOR_HANDLE, kMaxTargets> targetHandles{};
    std::array<uint64_t, kMaxTargets> targetSerials{};
    for (uint32_t i = 0; i < targetCount; ++i)
    {
        if (targets[i])
            UseTexture(*targets[i], D3D12_RESOURCE_STATE_RENDER_TARGET);
        const View& view = targets[i] ? targets[i]->target : nullTarget_;
        targetHandles[i] = view.handle;
        targetSerials[i] = view.serial;
    }
    View depthView;
    if (depth)
    {
        UseTexture(*depth, depthRead ? D3D12_RESOURCE_STATE_DEPTH_READ | kShaderRead
                                     : D3D12_RESOURCE_STATE_DEPTH_WRITE);
        depthView = depthRead ? depth->readOnlyDepth : depth->target;
    }
    else if (state.depthTarget)
        depthView = nullDepth_;
    FlushBarriers();

    ID3D12GraphicsCommandList* list = Record();
    if (bound_.pipeline != pipeline)
    {
        bound_.pipeline = pipeline;
        list->SetPipelineState(pipeline);
    }
    if (bound_.topology != state.topology)
    {
        bound_.topology = state.topology;
        list->IASetPrimitiveTopology(static_cast<D3D12_PRIMITIVE_TOPOLOGY>(state.topology));
    }
    if (!bound_.started || bound_.targetCount != targetCount || bound_.targets != targetSerials ||
        bound_.depthTarget != depthView.serial)
    {
        bound_.targetCount = targetCount;
        bound_.targets = targetSerials;
        bound_.depthTarget = depthView.serial;
        list->OMSetRenderTargets(targetCount, targetCount ? targetHandles.data() : nullptr, FALSE,
                                 depthView.serial ? &depthView.handle : nullptr);
    }
    if (!bound_.started || std::memcmp(&bound_.viewport, &draw.viewport, sizeof(Viewport)) != 0)
    {
        bound_.viewport = draw.viewport;
        const D3D12_VIEWPORT viewport = {draw.viewport.x,
                                         draw.viewport.y,
                                         draw.viewport.width,
                                         draw.viewport.height,
                                         std::clamp(draw.viewport.minZ, 0.0f, 1.0f),
                                         std::clamp(draw.viewport.maxZ, 0.0f, 1.0f)};
        list->RSSetViewports(1, &viewport);
    }
    if (!bound_.started || std::memcmp(&bound_.scissor, &draw.scissor, sizeof(Rect)) != 0)
    {
        bound_.scissor = draw.scissor;
        const D3D12_RECT scissor = {draw.scissor.left, draw.scissor.top, draw.scissor.right, draw.scissor.bottom};
        list->RSSetScissorRects(1, &scissor);
    }
    if (!bound_.started || std::memcmp(bound_.blendFactor.data(), draw.blendFactor, sizeof(draw.blendFactor)) != 0)
    {
        std::memcpy(bound_.blendFactor.data(), draw.blendFactor, sizeof(draw.blendFactor));
        list->OMSetBlendFactor(draw.blendFactor);
    }
    if (!bound_.started || bound_.stencilRef != draw.stencilRef)
    {
        bound_.stencilRef = draw.stencilRef;
        list->OMSetStencilRef(draw.stencilRef);
    }
    bound_.started = true;

    uint32_t firstChanged = kMaxVertexBuffers;
    uint32_t endChanged = 0;
    for (uint32_t i = 0; i < kMaxVertexBuffers; ++i)
    {
        if (std::memcmp(&bound_.vertexBuffers[i], &vertexBuffers[i], sizeof(D3D12_VERTEX_BUFFER_VIEW)) == 0)
            continue;
        firstChanged = std::min(firstChanged, i);
        endChanged = i + 1;
    }
    if (firstChanged < endChanged)
    {
        bound_.vertexBuffers = vertexBuffers;
        list->IASetVertexBuffers(firstChanged, endChanged - firstChanged, &vertexBuffers[firstChanged]);
    }
    if (indexed && std::memcmp(&bound_.indices, &indices, sizeof(indices)) != 0)
    {
        bound_.indices = indices;
        list->IASetIndexBuffer(&indices);
    }
    for (uint32_t i = 0; i < constants.size(); ++i)
    {
        if (!constants[i] || bound_.constants[i] == constants[i])
            continue;
        bound_.constants[i] = constants[i];
        list->SetGraphicsRootConstantBufferView(kRootConstants + i, constants[i]);
    }

    const uint64_t forcedRaw = bindingTier_ == D3D12_RESOURCE_BINDING_TIER_1 ? UINT64_MAX : 0;
    const uint64_t forcedMemory = bindingTier_ < D3D12_RESOURCE_BINDING_TIER_3 ? memoryMask : 0;
    BindTextures(kRootVertexTextures, vertexViews, bound_.tables.vertexTextures);
    BindTextures(kRootPixelTextures, pixelViews, bound_.tables.pixelTextures);
    BindRaw(kRootVertexRaw, raw, forcedRaw, kNullRawTable, bound_.tables.raw);
    BindRaw(kRootVertexMemory, memory, forcedMemory, kNullMemoryTable, bound_.tables.memory);
    if (copyCount_)
    {
        device_->CopyDescriptors(copyCount_, copyDest_.data(), nullptr, copyCount_, copySource_.data(), nullptr,
                                 D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    }

    if (indexed)
        list->DrawIndexedInstanced(draw.count, 1, draw.first, draw.baseVertex, 0);
    else
        list->DrawInstanced(draw.count, 1, draw.first, 0);
}

void D3D12Backend::Submit()
{
    Flush();
    RetireUploads(slices_, lastFence_);
    Collect();
}

void D3D12Backend::WaitIdle()
{
    Flush();
    Signal(); // after any Present too, which Flush's own fence may come before
    WaitFor(lastFence_);
    Collect();
}

TextureId D3D12Backend::BackBuffer()
{
    return backBuffers_[swapChain_->GetCurrentBackBufferIndex() % kBackBufferCount];
}

void D3D12Backend::BackBufferSize(uint32_t* width, uint32_t* height)
{
    const Texture* texture = textures_.Find(BackBuffer());
    *width = texture ? texture->desc.width : 1;
    *height = texture ? texture->desc.height : 1;
}

void D3D12Backend::Present(uint32_t syncInterval)
{
    if (Texture* texture = textures_.Find(BackBuffer()))
    {
        UseTexture(*texture, D3D12_RESOURCE_STATE_PRESENT);
        FlushBarriers();
    }
    Submit();
    const bool tear = !syncInterval && (swapChainFlags_ & DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING);
    swapChain_->Present(std::min(syncInterval, 4u), tear ? DXGI_PRESENT_ALLOW_TEARING : 0);

    // Keeps the CPU from running more than kFramesInFlight frames ahead, the next one included.
    Signal();
    frameFences_[frame_] = lastFence_;
    frame_ = (frame_ + 1) % kFramesInFlight;
    WaitFor(frameFences_[frame_]);
    Collect();
}

void D3D12Backend::Resize(uint32_t width, uint32_t height)
{
    if (!width || !height)
        return;
    WaitIdle();
    ReleaseBackBuffers();
    Collect();
    swapChain_->ResizeBuffers(kBackBufferCount, width, height, static_cast<DXGI_FORMAT>(kBackBufferFormat),
                              swapChainFlags_);
    CreateBackBuffers();
}
} // namespace

std::unique_ptr<Backend> CreateD3D12Backend(void* window, uint32_t width, uint32_t height, std::string* why)
{
    auto backend = std::make_unique<D3D12Backend>();
    if (!backend->Init(static_cast<HWND>(window), width, height, why))
        return nullptr;
    return backend;
}
} // namespace render
