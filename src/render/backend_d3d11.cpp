#include "render/backend.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <d3d11_1.h>
#include <dxgi1_5.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <bit>
#include <climits>
#include <cstring>
#include <deque>
#include <format>
#include <unordered_map>
#include <utility>
#include <vector>

#include "render/shader_library.h"

namespace render
{
namespace
{
using Microsoft::WRL::ComPtr;

constexpr uint32_t kUploadBlockSize = 4 * 1024 * 1024;
constexpr uint32_t kUploadKindCount = 3;
constexpr uint32_t kGeometryAlignment = 16;
constexpr uint32_t kWordSize = 4;      // the unit of raw buffer ranges
constexpr uint32_t kConstantSize = 16; // of one shader constant, the unit of constant buffer ranges
constexpr uint32_t kMaxConstants = 4096;
constexpr uint32_t kZeroBufferSize = 4096;
constexpr uint32_t kMemorySlotCount = kMaxMemorySlot - kFirstMemorySlot;
constexpr uint32_t kSlotGroupSize = 64;
constexpr uint32_t kSlotGroups = kMaxRawSlot / kSlotGroupSize; // textures, then raw buffers
constexpr size_t kMaxCachedViews = 4096;
constexpr uint64_t kCopyLifetime = 60; // in frames without use
constexpr UINT kSwapChainBuffers = 3;
constexpr UINT kAllLevels = UINT_MAX;
static_assert(kMaxTextureSlot == kSlotGroupSize && kFirstRawSlot == kSlotGroupSize);
static_assert(kMaxTargets <= kFirstMemorySlot); // render targets and written buffers share their slots

// Direct3D 11 only copies depth textures whole, so parts are drawn by shaders/depth_copy.hlsl.
constexpr uint32_t kStencilBits = 8;

struct DepthCopyConstants
{
    int32_t offset[2];
    uint32_t stencilBit;
    uint32_t unused;
};

// A texel of R32G8X24.
struct DepthTexel
{
    float depth;
    uint32_t stencil;
};

template <typename Int>
constexpr Int AlignUp(Int value, Int alignment)
{
    return (value + alignment - 1) / alignment * alignment;
}

uint64_t HashBytes(const void* data, size_t size)
{
    const auto* bytes = static_cast<const uint8_t*>(data);
    uint64_t hash = 0xCBF29CE484222325;
    for (size_t i = 0; i + sizeof(uint32_t) <= size; i += sizeof(uint32_t))
    {
        uint32_t word;
        std::memcpy(&word, bytes + i, sizeof(word));
        hash = (hash ^ word) * 0x100000001B3;
    }
    return hash ^ (hash >> 32);
}

struct PipelineHash
{
    size_t operator()(const PipelineState& state) const
    {
        return static_cast<size_t>(HashBytes(&state, sizeof(state)));
    }
};

struct PipelineEqual
{
    bool operator()(const PipelineState& a, const PipelineState& b) const
    {
        return std::memcmp(&a, &b, sizeof(a)) == 0;
    }
};

struct SamplerHash
{
    size_t operator()(const SamplerState& state) const
    {
        return static_cast<size_t>(HashBytes(&state, sizeof(state)));
    }
};

struct BlockSize
{
    uint32_t width;
    uint32_t height;
    uint32_t bytes;
};

BlockSize BlockOf(Format format)
{
    switch (format)
    {
    case DXGI_FORMAT_R8G8_B8G8_UNORM:
    case DXGI_FORMAT_G8R8_G8B8_UNORM:
        return {2, 1, 4};
    case DXGI_FORMAT_R9G9B9E5_SHAREDEXP:
        return {1, 1, 4};
    case DXGI_FORMAT_B5G6R5_UNORM:
    case DXGI_FORMAT_B5G5R5A1_UNORM:
    case DXGI_FORMAT_B4G4R4A4_UNORM:
    case DXGI_FORMAT_A4B4G4R4_UNORM:
        return {1, 1, 2};
    case DXGI_FORMAT_BC1_TYPELESS:
    case DXGI_FORMAT_BC1_UNORM:
    case DXGI_FORMAT_BC1_UNORM_SRGB:
    case DXGI_FORMAT_BC4_TYPELESS:
    case DXGI_FORMAT_BC4_UNORM:
    case DXGI_FORMAT_BC4_SNORM:
        return {4, 4, 8};
    default:
        break;
    }
    if ((format >= DXGI_FORMAT_BC2_TYPELESS && format <= DXGI_FORMAT_BC5_SNORM) ||
        (format >= DXGI_FORMAT_BC6H_TYPELESS && format <= DXGI_FORMAT_BC7_UNORM_SRGB))
        return {4, 4, 16};
    if (format <= DXGI_FORMAT_R32G32B32A32_SINT)
        return {1, 1, 16};
    if (format <= DXGI_FORMAT_R32G32B32_SINT)
        return {1, 1, 12};
    if (format <= DXGI_FORMAT_X32_TYPELESS_G8X24_UINT)
        return {1, 1, 8};
    if (format <= DXGI_FORMAT_X24_TYPELESS_G8_UINT)
        return {1, 1, 4};
    if (format <= DXGI_FORMAT_R16_SINT)
        return {1, 1, 2};
    if (format <= DXGI_FORMAT_R1_UNORM)
        return {1, 1, 1};
    return {1, 1, 4}; // the 32-bit BGRA ones
}

uint32_t RowBytes(const BlockSize& block, uint32_t width)
{
    return (width + block.width - 1) / block.width * block.bytes;
}

uint32_t RowCount(const BlockSize& block, uint32_t height)
{
    return (height + block.height - 1) / block.height;
}

uint32_t LevelSize(uint32_t size, uint32_t level)
{
    return std::max(size >> level, 1u);
}

uint32_t ArraySize(const TextureDesc& desc)
{
    return desc.kind == TextureKind::Array || desc.kind == TextureKind::Cube ? desc.depth : 1;
}

UINT Subresource(const TextureDesc& desc, uint32_t slice, uint32_t level)
{
    return desc.kind == TextureKind::Volume ? level : level + slice * desc.levels;
}

bool HasSubresource(const TextureDesc& desc, uint32_t slice, uint32_t level)
{
    if (level >= desc.levels)
        return false;
    return slice < (desc.kind == TextureKind::Volume ? LevelSize(desc.depth, level) : ArraySize(desc));
}

bool SameDesc(const TextureDesc& a, const TextureDesc& b)
{
    return a.format == b.format && a.kind == b.kind && a.width == b.width && a.height == b.height &&
           a.depth == b.depth && a.levels == b.levels && a.samples == b.samples && a.target == b.target;
}

D3D11_RESOURCE_DIMENSION DimensionOf(TextureKind kind)
{
    switch (kind)
    {
    case TextureKind::Volume:
        return D3D11_RESOURCE_DIMENSION_TEXTURE3D;
    case TextureKind::Line:
        return D3D11_RESOURCE_DIMENSION_TEXTURE1D;
    default:
        return D3D11_RESOURCE_DIMENSION_TEXTURE2D;
    }
}

bool ViewFits(const TextureDesc& desc, ViewKind view)
{
    const bool plane = DimensionOf(desc.kind) == D3D11_RESOURCE_DIMENSION_TEXTURE2D;
    switch (view)
    {
    case ViewKind::Flat:
    case ViewKind::Array:
        return plane && desc.samples == 1;
    case ViewKind::Multisample:
        return plane && desc.samples > 1;
    case ViewKind::Stencil:
        return plane && desc.samples == 1 && desc.format == kDepthFormat;
    case ViewKind::StencilMultisample:
        return plane && desc.samples > 1 && desc.format == kDepthFormat;
    case ViewKind::Volume:
        return desc.kind == TextureKind::Volume;
    case ViewKind::Cube:
        return desc.kind == TextureKind::Cube;
    case ViewKind::Line:
        return desc.kind == TextureKind::Line;
    }
    return false;
}

bool WritesDepthStencil(const PipelineState& state)
{
    const auto changes = [](const StencilFace& face)
    {
        return face.fail != D3D11_STENCIL_OP_KEEP || face.depthFail != D3D11_STENCIL_OP_KEEP ||
               face.pass != D3D11_STENCIL_OP_KEEP;
    };
    if (state.depthEnable && state.depthWrite)
        return true;
    return state.stencilEnable && state.stencilWriteMask && (changes(state.front) || changes(state.back));
}

std::string Failure(const char* what, HRESULT result)
{
    return std::format("{} (0x{:08X})", what, static_cast<uint32_t>(result));
}

struct TextureView
{
    ViewKind kind;
    uint32_t firstLevel;
    ComPtr<ID3D11ShaderResourceView> object; // null when it couldn't be made, so that it isn't tried again
};

struct Texture
{
    TextureDesc desc{};
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11RenderTargetView> color;
    ComPtr<ID3D11DepthStencilView> depth;
    ComPtr<ID3D11DepthStencilView> readOnlyDepth; // can be bound while shaders read the texture
    std::vector<TextureView> views;
};

struct Buffer
{
    ComPtr<ID3D11Buffer> object;
    uint32_t size = 0;
    std::unordered_map<uint64_t, ComPtr<ID3D11ShaderResourceView>> readViews; // by range
    std::unordered_map<uint64_t, ComPtr<ID3D11UnorderedAccessView>> writeViews;
};

struct PendingRead
{
    ComPtr<ID3D11Resource> staging;
    uint32_t rowBytes = 0; // a buffer is one row
    uint32_t rows = 0;
};

struct Shader
{
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11GeometryShader> geometry;
    ComPtr<ID3D11PixelShader> pixel;
    std::vector<uint8_t> bytecode; // a vertex shader's, for its input layouts
};

struct Layout
{
    ComPtr<ID3D11InputLayout> object;
    uint32_t streams = 0; // a bit for each vertex buffer it reads
};

// Handles are an index plus one with a generation above it, so one that was destroyed no longer finds anything.
template <typename Id, typename T>
class SlotTable
{
public:
    Id Add(T value)
    {
        uint32_t index = static_cast<uint32_t>(m_entries.size());
        if (m_free.empty())
        {
            m_entries.emplace_back();
        }
        else
        {
            index = m_free.back();
            m_free.pop_back();
        }
        Entry& entry = m_entries[index];
        entry.value = std::move(value);
        entry.live = true;
        return static_cast<Id>((entry.generation << kIndexBits) | (index + 1));
    }

    T* Find(Id id)
    {
        Entry* entry = FindEntry(id);
        return entry ? &entry->value : nullptr;
    }

    void Remove(Id id)
    {
        Entry* entry = FindEntry(id);
        if (!entry)
            return;
        entry->value = T{};
        entry->live = false;
        entry->generation = (entry->generation + 1) & (UINT32_MAX >> kIndexBits);
        m_free.push_back((static_cast<uint32_t>(id) & kIndexMask) - 1);
    }

    template <typename Action>
    void ForEach(Action action)
    {
        for (Entry& entry : m_entries)
        {
            if (entry.live)
                action(entry.value);
        }
    }

private:
    static constexpr uint32_t kIndexBits = 20;
    static constexpr uint32_t kIndexMask = (1u << kIndexBits) - 1;

    struct Entry
    {
        T value{};
        uint32_t generation = 0;
        bool live = false;
    };

    Entry* FindEntry(Id id)
    {
        const uint32_t bits = static_cast<uint32_t>(id);
        const uint32_t index = (bits & kIndexMask) - 1; // None wraps around to one that's never there
        if (index >= m_entries.size())
            return nullptr;
        Entry& entry = m_entries[index];
        return entry.live && entry.generation == bits >> kIndexBits ? &entry : nullptr;
    }

    std::deque<Entry> m_entries; // a deque, so that adding doesn't move what others point to
    std::vector<uint32_t> m_free;
};

struct FixedStates
{
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11DepthStencilState> depth;
    ComPtr<ID3D11RasterizerState> raster;
};

struct UploadRing
{
    std::vector<BufferId> blocks;
    size_t current = 0;
    uint32_t used = 0;
    std::vector<BufferId> oversized; // until the next Submit
};

// Stand-ins for resources a draw both reads and writes, which Direct3D 11 doesn't allow. Reused between draws.
struct TextureCopy
{
    Texture texture;
    const Texture* source = nullptr;
    uint64_t draw = 0; // the last one that used it
    uint64_t frame = 0;
};

struct BufferCopy
{
    Buffer buffer;
    const Buffer* source = nullptr; // null for one that's written
    uint64_t draw = 0;
    uint64_t frame = 0;
};

struct WriteBack
{
    ID3D11Buffer* dest;
    ID3D11Buffer* source;
    UINT offset;
    UINT size;
};

struct WantedView
{
    uint32_t stage;
    uint32_t slot;
    ID3D11ShaderResourceView* view;
    ID3D11Resource* resource;
};

struct DirtyRange
{
    uint32_t first = UINT32_MAX;
    uint32_t last = 0;

    void Add(uint32_t slot)
    {
        first = std::min(first, slot);
        last = std::max(last, slot);
    }
    bool Empty() const
    {
        return first > last;
    }
    UINT Count() const
    {
        return last - first + 1;
    }
};

struct Outputs
{
    std::array<ID3D11RenderTargetView*, kMaxTargets> colors{};
    ID3D11DepthStencilView* depth = nullptr;
    std::array<ID3D11UnorderedAccessView*, kMemorySlotCount> memory{};
    std::array<ID3D11Resource*, kMaxTargets> colorResources{};
    ID3D11Resource* depthResource = nullptr; // null when it's bound to be read only
    std::array<ID3D11Resource*, kMemorySlotCount> memoryResources{};

    bool operator==(const Outputs&) const = default;

    bool WritesMemory(const ID3D11Resource* resource) const
    {
        return std::find(memoryResources.begin(), memoryResources.end(), resource) != memoryResources.end();
    }
    bool WritesTexture(const ID3D11Resource* resource) const
    {
        return resource == depthResource ||
               std::find(colorResources.begin(), colorResources.end(), resource) != colorResources.end();
    }
};

struct ViewSlots
{
    std::array<ID3D11ShaderResourceView*, kMaxRawSlot> views{};
    std::array<ID3D11Resource*, kMaxRawSlot> resources{};
    std::array<uint64_t, kSlotGroups> used{};
};

struct VertexStreams
{
    std::array<ID3D11Buffer*, kMaxVertexBuffers> buffers{};
    std::array<UINT, kMaxVertexBuffers> strides{};
    std::array<UINT, kMaxVertexBuffers> offsets{};
};

struct ConstantRanges
{
    std::array<ID3D11Buffer*, kConstantSlots> buffers{};
    std::array<UINT, kConstantSlots> firsts{};
    std::array<UINT, kConstantSlots> counts{};

    bool operator==(const ConstantRanges&) const = default;
};

using SamplerSlots = std::array<ID3D11SamplerState*, kMaxSamplerSlot>;

// What the context has bound; its defaults are what ClearState leaves. The context keeps bound objects alive, so a
// pointer in here can't come to mean another object.
struct BoundState
{
    Outputs outputs;
    std::array<ViewSlots, kStageCount> views;
    std::array<SamplerSlots, kStageCount> samplers{};
    std::array<ConstantRanges, kStageCount> constants;
    VertexStreams streams;
    ID3D11Buffer* indices = nullptr;
    DXGI_FORMAT indexFormat = DXGI_FORMAT_UNKNOWN;
    UINT indexOffset = 0;
    ID3D11InputLayout* layout = nullptr;
    D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    ID3D11VertexShader* vertex = nullptr;
    ID3D11GeometryShader* geometry = nullptr;
    ID3D11PixelShader* pixel = nullptr;
    ID3D11BlendState* blend = nullptr;
    std::array<float, 4> blendFactor{};
    ID3D11DepthStencilState* depth = nullptr;
    UINT stencilRef = 0;
    ID3D11RasterizerState* raster = nullptr;
    D3D11_VIEWPORT viewport{};
    D3D11_RECT scissor{};
};

class D3D11Backend final : public Backend
{
public:
    bool Initialize(HWND window, uint32_t width, uint32_t height, std::string& why);

    bool CanDrawTo(Format format) override;
    TextureId CreateTexture(const TextureDesc& desc) override;
    void DestroyTexture(TextureId texture) override;
    BufferId CreateBuffer(uint32_t size) override;
    void DestroyBuffer(BufferId buffer) override;
    ShaderId CreateShader(Stage stage, std::span<const uint8_t> bytecode) override;
    void DestroyShader(ShaderId shader) override;
    LayoutId CreateLayout(std::span<const LayoutElement> elements, ShaderId shader) override;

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

    void Submit() override;
    void WaitIdle() override;

    TextureId BackBuffer() override;
    void BackBufferSize(uint32_t* width, uint32_t* height) override;
    void Present(uint32_t syncInterval) override;
    void Resize(uint32_t width, uint32_t height) override;

private:
    bool CreateDevice(std::string& why);
    bool CheckDevice(std::string& why);
    bool CreateSwapChain(HWND window, uint32_t width, uint32_t height, std::string& why);
    bool CreateDepthCopy(std::string& why);
    bool AcquireBackBuffer();

    HRESULT CreateResource(const TextureDesc& desc, D3D11_USAGE usage, const D3D11_SUBRESOURCE_DATA* initial,
                           ComPtr<ID3D11Resource>& out);
    bool BuildTexture(const TextureDesc& desc, Texture& texture);
    bool BuildBuffer(uint32_t size, Buffer& buffer);
    ComPtr<ID3D11RenderTargetView> CreateColorView(const Texture& texture, uint32_t level);
    ComPtr<ID3D11DepthStencilView> CreateDepthView(const Texture& texture, uint32_t slice, uint32_t slices,
                                                   uint32_t level, UINT flags);
    ID3D11ShaderResourceView* TextureViewOf(Texture& texture, ViewKind kind, uint32_t firstLevel);
    ID3D11ShaderResourceView* ReadViewOf(Buffer& buffer, const BufferSlice& slice);
    ID3D11UnorderedAccessView* WriteViewOf(Buffer& buffer, const BufferSlice& slice);
    BufferId CreateUploadBuffer(UploadKind kind, uint32_t size);
    void ResetUploads();

    bool PrepareStaging(const Texture& like);
    bool MapLevel(const Texture& texture, uint32_t slice, uint32_t level, D3D11_MAPPED_SUBRESOURCE& mapped);
    void WriteDepth(const Texture& texture, uint32_t slice, uint32_t level, const void* data, uint32_t rowPitch);
    void CopyThroughMemory(const Texture& dest, uint32_t destSlice, uint32_t destLevel, uint32_t destX,
                           uint32_t destY, const Texture& source, uint32_t sourceSlice, uint32_t sourceLevel,
                           const D3D11_BOX& box);
    void CopyDepthPart(const Texture& dest, uint32_t destSlice, uint32_t destLevel, uint32_t destX, uint32_t destY,
                       const Texture& source, uint32_t sourceSlice, uint32_t sourceLevel, const D3D11_BOX& box);

    Texture* CopyForReading(const Texture& source);
    BufferCopy* TakeBufferCopy(uint32_t size, const Buffer* source);
    Buffer* Readable(Buffer& buffer, const BufferSlice& slice, const Outputs& outputs);
    void CopyRange(const Buffer& dest, const Buffer& source, const BufferSlice& slice);
    void TrimCaches();

    const FixedStates& StatesFor(const PipelineState& state);
    ID3D11SamplerState* SamplerFor(const SamplerState& state);

    Outputs CollectOutputs(const DrawCall& draw);
    void CollectViews(const DrawCall& draw, const Outputs& outputs);
    void Want(Stage stage, uint32_t slot, ID3D11ShaderResourceView* view, ID3D11Resource* resource);
    void ReleaseInputs(const Outputs& next);
    void BindOutputs(const Outputs& next);
    void BindViews();
    void BindSamplers(std::span<const SamplerBinding> samplers);
    void BindConstants(const DrawCall& draw);
    void BindGeometry(const DrawCall& draw, const VertexStreams& streams, ID3D11Buffer* indices);
    void BindStates(const DrawCall& draw);
    void ClearBindings();

    void SetViews(uint32_t stage, UINT first, UINT count, ID3D11ShaderResourceView* const* views);
    void SetSamplers(uint32_t stage, UINT first, UINT count, ID3D11SamplerState* const* samplers);
    void SetConstants(uint32_t stage, const ConstantRanges& ranges);

    ComPtr<ID3D11Device> m_device;
    ComPtr<ID3D11DeviceContext1> m_context;
    ComPtr<IDXGISwapChain1> m_swapChain;
    UINT m_swapChainFlags = 0;
    ComPtr<ID3D11Query> m_idle;

    SlotTable<TextureId, Texture> m_textures;
    SlotTable<BufferId, Buffer> m_buffers;
    SlotTable<ShaderId, Shader> m_shaders;
    SlotTable<LayoutId, Layout> m_layouts;
    SlotTable<ReadId, PendingRead> m_reads;
    TextureId m_backBuffer = TextureId::None;
    ComPtr<ID3D11Buffer> m_zeros;

    std::array<UploadRing, kUploadKindCount> m_rings;
    Texture m_staging;
    ComPtr<ID3D11Buffer> m_stagingBuffer;
    uint32_t m_stagingBufferSize = 0;

    std::unordered_map<PipelineState, FixedStates, PipelineHash, PipelineEqual> m_states;
    PipelineState m_lastState{};
    const FixedStates* m_lastStates = nullptr;
    std::unordered_map<SamplerState, ComPtr<ID3D11SamplerState>, SamplerHash> m_samplers;

    BoundState m_bound;
    uint64_t m_draw = 0;
    uint64_t m_frame = 0;
    std::vector<std::unique_ptr<TextureCopy>> m_textureCopies;
    std::vector<std::unique_ptr<BufferCopy>> m_bufferCopies;
    std::vector<WriteBack> m_writeBacks;
    std::vector<WantedView> m_wanted;
    std::array<std::array<uint64_t, kSlotGroups>, kStageCount> m_wantedSlots{};

    ComPtr<ID3D11VertexShader> m_copyVertex;
    ComPtr<ID3D11PixelShader> m_copyDepth;
    ComPtr<ID3D11PixelShader> m_copyStencil;
    ComPtr<ID3D11RasterizerState> m_copyRaster;
    std::array<ComPtr<ID3D11DepthStencilState>, 1 + kStencilBits> m_copyStates;
};

bool D3D11Backend::Initialize(HWND window, uint32_t width, uint32_t height, std::string& why)
{
    if (!CreateDevice(why) || !CheckDevice(why) || !CreateDepthCopy(why))
        return false;

    const D3D11_QUERY_DESC query{D3D11_QUERY_EVENT, 0};
    HRESULT result = m_device->CreateQuery(&query, m_idle.GetAddressOf());
    if (FAILED(result))
    {
        why = Failure("Direct3D 11 couldn't create an event query", result);
        return false;
    }

    const std::vector<uint8_t> zeros(kZeroBufferSize);
    const D3D11_SUBRESOURCE_DATA initial{zeros.data(), 0, 0};
    const D3D11_BUFFER_DESC desc{kZeroBufferSize, D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0};
    result = m_device->CreateBuffer(&desc, &initial, m_zeros.GetAddressOf());
    if (FAILED(result))
    {
        why = Failure("Direct3D 11 couldn't create a buffer", result);
        return false;
    }
    return CreateSwapChain(window, width, height, why);
}

bool D3D11Backend::CreateDevice(std::string& why)
{
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_1; // the first where vertex shaders write to buffers
    ComPtr<ID3D11DeviceContext> context;
    const auto create = [&](UINT flags)
    {
        return ::D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, &level, 1, D3D11_SDK_VERSION,
                                   m_device.ReleaseAndGetAddressOf(), nullptr, context.ReleaseAndGetAddressOf());
    };

    HRESULT result = E_FAIL;
#ifdef _DEBUG
    result = create(D3D11_CREATE_DEVICE_DEBUG); // fails where the debug layer isn't installed
#endif
    if (FAILED(result))
        result = create(0);
    if (FAILED(result))
    {
        why = Failure("The graphics card or its driver doesn't support Direct3D 11 at feature level 11_1", result);
        return false;
    }

    result = context.As(&m_context);
    if (FAILED(result))
    {
        why = Failure("The Direct3D 11.1 runtime is missing", result);
        return false;
    }
    return true;
}

bool D3D11Backend::CheckDevice(std::string& why)
{
    D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
    const HRESULT result = m_device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS, &options, sizeof(options));
    if (FAILED(result) || !options.ConstantBufferOffsetting || !options.MapNoOverwriteOnDynamicConstantBuffer ||
        !options.MapNoOverwriteOnDynamicBufferSRV)
    {
        why = "The graphics driver lacks Direct3D 11.1's partial updates and offsets of buffers";
        return false;
    }

    return true;
}

bool D3D11Backend::CreateSwapChain(HWND window, uint32_t width, uint32_t height, std::string& why)
{
    ComPtr<IDXGIDevice> device;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    HRESULT result = m_device.As(&device);
    if (SUCCEEDED(result))
        result = device->GetAdapter(adapter.GetAddressOf());
    if (SUCCEEDED(result))
        result = adapter->GetParent(IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(result))
    {
        why = Failure("DXGI 1.2 is missing", result);
        return false;
    }

    BOOL tearing = FALSE;
    ComPtr<IDXGIFactory5> factory5;
    if (SUCCEEDED(factory.As(&factory5)) &&
        FAILED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing))))
        tearing = FALSE;
    m_swapChainFlags = tearing ? static_cast<UINT>(DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) : 0;

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = std::max(width, 1u);
    desc.Height = std::max(height, 1u);
    desc.Format = static_cast<DXGI_FORMAT>(kBackBufferFormat);
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT | DXGI_USAGE_SHADER_INPUT;
    desc.BufferCount = kSwapChainBuffers;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    desc.Flags = m_swapChainFlags;
    result = factory->CreateSwapChainForHwnd(m_device.Get(), window, &desc, nullptr, nullptr,
                                             m_swapChain.GetAddressOf());
    if (FAILED(result))
    {
        why = Failure("DXGI couldn't create the window's swap chain", result);
        return false;
    }
    factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);

    if (!AcquireBackBuffer())
    {
        why = "Direct3D 11 couldn't draw to the window's swap chain";
        return false;
    }
    return true;
}

bool D3D11Backend::CreateDepthCopy(std::string& why)
{
    const std::span<const uint8_t> vertex = FindProgram("depth_copy.CopyVertex")->code;
    const std::span<const uint8_t> depth = FindProgram("depth_copy.CopyDepth")->code;
    const std::span<const uint8_t> stencil = FindProgram("depth_copy.CopyStencil")->code;
    HRESULT result = m_device->CreateVertexShader(vertex.data(), vertex.size(), nullptr, m_copyVertex.GetAddressOf());
    if (SUCCEEDED(result))
        result = m_device->CreatePixelShader(depth.data(), depth.size(), nullptr, m_copyDepth.GetAddressOf());
    if (SUCCEEDED(result))
        result = m_device->CreatePixelShader(stencil.data(), stencil.size(), nullptr, m_copyStencil.GetAddressOf());

    D3D11_RASTERIZER_DESC raster{};
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    if (SUCCEEDED(result))
        result = m_device->CreateRasterizerState(&raster, m_copyRaster.GetAddressOf());

    // The first pass writes the depth and zeroes the stencil, each other one sets the stencil bit that's its mask.
    for (uint32_t pass = 0; pass < m_copyStates.size() && SUCCEEDED(result); ++pass)
    {
        const D3D11_DEPTH_STENCILOP_DESC replace{D3D11_STENCIL_OP_REPLACE, D3D11_STENCIL_OP_REPLACE,
                                                 D3D11_STENCIL_OP_REPLACE, D3D11_COMPARISON_ALWAYS};
        D3D11_DEPTH_STENCIL_DESC desc{};
        desc.DepthEnable = pass == 0;
        desc.DepthWriteMask = pass == 0 ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
        desc.DepthFunc = D3D11_COMPARISON_ALWAYS;
        desc.StencilEnable = TRUE;
        desc.StencilReadMask = 0xFF;
        desc.StencilWriteMask = static_cast<UINT8>(pass == 0 ? 0xFF : 1u << (pass - 1));
        desc.FrontFace = replace;
        desc.BackFace = replace;
        result = m_device->CreateDepthStencilState(&desc, m_copyStates[pass].GetAddressOf());
    }
    if (FAILED(result))
        why = Failure("Direct3D 11 couldn't prepare the copying of depth textures", result);
    return SUCCEEDED(result);
}

bool D3D11Backend::AcquireBackBuffer()
{
    ComPtr<ID3D11Texture2D> buffer;
    if (FAILED(m_swapChain->GetBuffer(0, IID_PPV_ARGS(buffer.GetAddressOf()))))
        return false;
    D3D11_TEXTURE2D_DESC desc{};
    buffer->GetDesc(&desc);

    Texture texture;
    texture.desc = {kBackBufferFormat, TextureKind::Flat, desc.Width, desc.Height, 1, 1, 1, true};
    texture.resource = buffer;
    texture.color = CreateColorView(texture, 0);
    if (!texture.color)
        return false;
    m_backBuffer = m_textures.Add(std::move(texture));
    return true;
}

HRESULT D3D11Backend::CreateResource(const TextureDesc& desc, D3D11_USAGE usage,
                                     const D3D11_SUBRESOURCE_DATA* initial, ComPtr<ID3D11Resource>& out)
{
    const bool depth = desc.format == kDepthFormat;
    const DXGI_FORMAT format = depth ? DXGI_FORMAT_R32G8X24_TYPELESS : static_cast<DXGI_FORMAT>(desc.format);
    UINT bind = 0;
    UINT access = 0;
    if (usage == D3D11_USAGE_STAGING)
        access = D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE;
    else if (depth) // even if it isn't a target, since depth can only be zeroed or copied in part by drawing
        bind = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_DEPTH_STENCIL;
    else
        bind = D3D11_BIND_SHADER_RESOURCE | (desc.target ? D3D11_BIND_RENDER_TARGET : 0u);

    HRESULT result = E_INVALIDARG;
    switch (DimensionOf(desc.kind))
    {
    case D3D11_RESOURCE_DIMENSION_TEXTURE3D:
    {
        const D3D11_TEXTURE3D_DESC volume{desc.width, desc.height, desc.depth, desc.levels, format, usage, bind,
                                          access, 0};
        ComPtr<ID3D11Texture3D> object;
        result = m_device->CreateTexture3D(&volume, initial, object.GetAddressOf());
        out = object;
        break;
    }
    case D3D11_RESOURCE_DIMENSION_TEXTURE1D:
    {
        const D3D11_TEXTURE1D_DESC line{desc.width, desc.levels, 1, format, usage, bind, access, 0};
        ComPtr<ID3D11Texture1D> object;
        result = m_device->CreateTexture1D(&line, initial, object.GetAddressOf());
        out = object;
        break;
    }
    default:
    {
        D3D11_TEXTURE2D_DESC flat{};
        flat.Width = desc.width;
        flat.Height = desc.height;
        flat.MipLevels = desc.levels;
        flat.ArraySize = ArraySize(desc);
        flat.Format = format;
        flat.SampleDesc.Count = desc.samples;
        flat.Usage = usage;
        flat.BindFlags = bind;
        flat.CPUAccessFlags = access;
        flat.MiscFlags = desc.kind == TextureKind::Cube ? static_cast<UINT>(D3D11_RESOURCE_MISC_TEXTURECUBE) : 0;
        ComPtr<ID3D11Texture2D> object;
        result = m_device->CreateTexture2D(&flat, initial, object.GetAddressOf());
        out = object;
        break;
    }
    }
    return result;
}

bool D3D11Backend::BuildTexture(const TextureDesc& desc, Texture& texture)
{
    texture.desc = desc;
    texture.desc.levels = std::max(desc.levels, 1u);
    texture.desc.samples = std::max(desc.samples, 1u);
    texture.desc.depth = std::max(desc.depth, 1u);
    const TextureDesc& actual = texture.desc;

    if (actual.format == kDepthFormat)
    {
        if (FAILED(CreateResource(actual, D3D11_USAGE_DEFAULT, nullptr, texture.resource)))
            return false;
        for (uint32_t level = 0; level < actual.levels; ++level)
        {
            const ComPtr<ID3D11DepthStencilView> view = CreateDepthView(texture, 0, ArraySize(actual), level, 0);
            if (!view)
                return false;
            m_context->ClearDepthStencilView(view.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 0.0f, 0);
            if (level == 0)
                texture.depth = view;
        }
        texture.readOnlyDepth =
            CreateDepthView(texture, 0, ArraySize(actual), 0, D3D11_DSV_READ_ONLY_DEPTH | D3D11_DSV_READ_ONLY_STENCIL);
        return texture.readOnlyDepth != nullptr;
    }

    if (actual.target)
    {
        if (FAILED(CreateResource(actual, D3D11_USAGE_DEFAULT, nullptr, texture.resource)))
            return false;
        for (uint32_t level = 0; level < actual.levels; ++level)
        {
            const ComPtr<ID3D11RenderTargetView> view = CreateColorView(texture, level);
            if (!view)
                return false;
            const float zero[4]{};
            m_context->ClearRenderTargetView(view.Get(), zero);
            if (level == 0)
                texture.color = view;
        }
        return true;
    }

    // Every subresource starts from the same zeros, enough for the biggest.
    const bool volume = actual.kind == TextureKind::Volume;
    const BlockSize block = BlockOf(actual.format);
    const size_t slices = volume ? actual.depth : 1;
    const std::vector<uint8_t> zeros(size_t{RowBytes(block, actual.width)} * RowCount(block, actual.height) * slices);
    std::vector<D3D11_SUBRESOURCE_DATA> initial;
    for (uint32_t slice = 0; slice < ArraySize(actual); ++slice)
    {
        for (uint32_t level = 0; level < actual.levels; ++level)
        {
            const UINT row = RowBytes(block, LevelSize(actual.width, level));
            initial.push_back({zeros.data(), row, row * RowCount(block, LevelSize(actual.height, level))});
        }
    }
    return SUCCEEDED(CreateResource(actual, D3D11_USAGE_DEFAULT, initial.data(), texture.resource));
}

bool D3D11Backend::BuildBuffer(uint32_t size, Buffer& buffer)
{
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = AlignUp(std::max(size, 1u), kRawAlignment);
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_INDEX_BUFFER | D3D11_BIND_SHADER_RESOURCE |
                     D3D11_BIND_UNORDERED_ACCESS;
    desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
    buffer.size = desc.ByteWidth;
    return SUCCEEDED(m_device->CreateBuffer(&desc, nullptr, buffer.object.GetAddressOf()));
}

ComPtr<ID3D11RenderTargetView> D3D11Backend::CreateColorView(const Texture& texture, uint32_t level)
{
    D3D11_RENDER_TARGET_VIEW_DESC desc{};
    desc.Format = static_cast<DXGI_FORMAT>(texture.desc.format);
    switch (texture.desc.kind)
    {
    case TextureKind::Flat:
        desc.ViewDimension =
            texture.desc.samples > 1 ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D;
        if (texture.desc.samples == 1)
            desc.Texture2D.MipSlice = level;
        break;
    case TextureKind::Cube:
    case TextureKind::Array:
        desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
        desc.Texture2DArray = {level, 0, ArraySize(texture.desc)};
        break;
    case TextureKind::Volume:
        desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE3D;
        desc.Texture3D = {level, 0, LevelSize(texture.desc.depth, level)};
        break;
    case TextureKind::Line:
        desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE1D;
        desc.Texture1D.MipSlice = level;
        break;
    }
    ComPtr<ID3D11RenderTargetView> view;
    m_device->CreateRenderTargetView(texture.resource.Get(), &desc, view.GetAddressOf());
    return view;
}

ComPtr<ID3D11DepthStencilView> D3D11Backend::CreateDepthView(const Texture& texture, uint32_t slice, uint32_t slices,
                                                             uint32_t level, UINT flags)
{
    D3D11_DEPTH_STENCIL_VIEW_DESC desc{};
    desc.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    desc.Flags = flags;
    if (texture.desc.samples > 1)
    {
        desc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DMS;
    }
    else if (texture.desc.kind == TextureKind::Flat)
    {
        desc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        desc.Texture2D.MipSlice = level;
    }
    else
    {
        desc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
        desc.Texture2DArray = {level, slice, slices};
    }
    ComPtr<ID3D11DepthStencilView> view;
    m_device->CreateDepthStencilView(texture.resource.Get(), &desc, view.GetAddressOf());
    return view;
}

ID3D11ShaderResourceView* D3D11Backend::TextureViewOf(Texture& texture, ViewKind kind, uint32_t firstLevel)
{
    if (!ViewFits(texture.desc, kind))
        return nullptr;
    const UINT level = std::min(firstLevel, texture.desc.levels - 1);
    for (const TextureView& view : texture.views)
    {
        if (view.kind == kind && view.firstLevel == level)
            return view.object.Get();
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
    desc.Format = static_cast<DXGI_FORMAT>(texture.desc.format);
    if (kind == ViewKind::Stencil || kind == ViewKind::StencilMultisample)
        desc.Format = DXGI_FORMAT_X32_TYPELESS_G8X24_UINT;
    else if (texture.desc.format == kDepthFormat)
        desc.Format = DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    switch (kind)
    {
    case ViewKind::Flat:
    case ViewKind::Stencil:
        desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        desc.Texture2D = {level, kAllLevels};
        break;
    case ViewKind::Volume:
        desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE3D;
        desc.Texture3D = {level, kAllLevels};
        break;
    case ViewKind::Cube:
        desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
        desc.TextureCube = {level, kAllLevels};
        break;
    case ViewKind::Array:
        desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        desc.Texture2DArray = {level, kAllLevels, 0, ArraySize(texture.desc)};
        break;
    case ViewKind::Multisample:
    case ViewKind::StencilMultisample:
        desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
        break;
    case ViewKind::Line:
        desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE1D;
        desc.Texture1D = {level, kAllLevels};
        break;
    }
    TextureView view{kind, level, nullptr};
    m_device->CreateShaderResourceView(texture.resource.Get(), &desc, view.object.GetAddressOf());
    return texture.views.emplace_back(std::move(view)).object.Get();
}

// The range of a raw view in words, clipped to the buffer.
bool RawRange(const Buffer& buffer, const BufferSlice& slice, UINT& first, UINT& count)
{
    if (slice.offset >= buffer.size || slice.size == 0)
        return false;
    const uint32_t size = std::min(slice.size, buffer.size - slice.offset);
    first = slice.offset / kWordSize;
    count = AlignUp(size, kWordSize) / kWordSize;
    return true;
}

ID3D11ShaderResourceView* D3D11Backend::ReadViewOf(Buffer& buffer, const BufferSlice& slice)
{
    D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
    desc.Format = DXGI_FORMAT_R32_TYPELESS;
    desc.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
    desc.BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
    if (!RawRange(buffer, slice, desc.BufferEx.FirstElement, desc.BufferEx.NumElements))
        return nullptr;

    const uint64_t key = uint64_t{desc.BufferEx.FirstElement} << 32 | desc.BufferEx.NumElements;
    if (const auto found = buffer.readViews.find(key); found != buffer.readViews.end())
        return found->second.Get();
    ComPtr<ID3D11ShaderResourceView> view;
    m_device->CreateShaderResourceView(buffer.object.Get(), &desc, view.GetAddressOf());
    return buffer.readViews.emplace(key, std::move(view)).first->second.Get();
}

ID3D11UnorderedAccessView* D3D11Backend::WriteViewOf(Buffer& buffer, const BufferSlice& slice)
{
    D3D11_UNORDERED_ACCESS_VIEW_DESC desc{};
    desc.Format = DXGI_FORMAT_R32_TYPELESS;
    desc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    desc.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
    if (!RawRange(buffer, slice, desc.Buffer.FirstElement, desc.Buffer.NumElements))
        return nullptr;

    const uint64_t key = uint64_t{desc.Buffer.FirstElement} << 32 | desc.Buffer.NumElements;
    if (const auto found = buffer.writeViews.find(key); found != buffer.writeViews.end())
        return found->second.Get();
    ComPtr<ID3D11UnorderedAccessView> view;
    m_device->CreateUnorderedAccessView(buffer.object.Get(), &desc, view.GetAddressOf());
    return buffer.writeViews.emplace(key, std::move(view)).first->second.Get();
}

bool D3D11Backend::CanDrawTo(Format format)
{
    UINT support = 0;
    return SUCCEEDED(m_device->CheckFormatSupport(static_cast<DXGI_FORMAT>(format), &support)) &&
           support & D3D11_FORMAT_SUPPORT_RENDER_TARGET;
}

TextureId D3D11Backend::CreateTexture(const TextureDesc& desc)
{
    Texture texture;
    if (!BuildTexture(desc, texture))
        return TextureId::None;
    return m_textures.Add(std::move(texture));
}

void D3D11Backend::DestroyTexture(TextureId texture)
{
    if (texture != m_backBuffer)
        m_textures.Remove(texture);
}

BufferId D3D11Backend::CreateBuffer(uint32_t size)
{
    Buffer buffer;
    if (!BuildBuffer(size, buffer))
        return BufferId::None;
    return m_buffers.Add(std::move(buffer));
}

void D3D11Backend::DestroyBuffer(BufferId buffer)
{
    m_buffers.Remove(buffer);
}

ShaderId D3D11Backend::CreateShader(Stage stage, std::span<const uint8_t> bytecode)
{
    Shader shader;
    HRESULT result = E_INVALIDARG;
    switch (stage)
    {
    case Stage::Vertex:
        result = m_device->CreateVertexShader(bytecode.data(), bytecode.size(), nullptr,
                                              shader.vertex.GetAddressOf());
        shader.bytecode.assign(bytecode.begin(), bytecode.end());
        break;
    case Stage::Geometry:
        result = m_device->CreateGeometryShader(bytecode.data(), bytecode.size(), nullptr,
                                                shader.geometry.GetAddressOf());
        break;
    case Stage::Pixel:
        result = m_device->CreatePixelShader(bytecode.data(), bytecode.size(), nullptr, shader.pixel.GetAddressOf());
        break;
    }
    return SUCCEEDED(result) ? m_shaders.Add(std::move(shader)) : ShaderId::None;
}

void D3D11Backend::DestroyShader(ShaderId shader)
{
    m_shaders.Remove(shader);
}

LayoutId D3D11Backend::CreateLayout(std::span<const LayoutElement> elements, ShaderId shader)
{
    const Shader* found = m_shaders.Find(shader);
    if (!found || found->bytecode.empty() || elements.empty())
        return LayoutId::None;

    Layout layout;
    std::vector<D3D11_INPUT_ELEMENT_DESC> descs;
    descs.reserve(elements.size());
    for (const LayoutElement& element : elements)
    {
        if (element.stream >= kMaxVertexBuffers)
            return LayoutId::None;
        layout.streams |= 1u << element.stream;
        descs.push_back({element.semantic, element.index, static_cast<DXGI_FORMAT>(element.format), element.stream,
                         element.offset, D3D11_INPUT_PER_VERTEX_DATA, 0});
    }
    const HRESULT result =
        m_device->CreateInputLayout(descs.data(), static_cast<UINT>(descs.size()), found->bytecode.data(),
                                    found->bytecode.size(), layout.object.GetAddressOf());
    return SUCCEEDED(result) ? m_layouts.Add(std::move(layout)) : LayoutId::None;
}

// A volume's data goes from slice to the last one of the level.
void D3D11Backend::WriteTexture(TextureId texture, uint32_t slice, uint32_t level, const void* data,
                                uint32_t rowPitch, uint32_t slicePitch)
{
    const Texture* dest = m_textures.Find(texture);
    if (!dest || !data || dest->desc.samples > 1 || !HasSubresource(dest->desc, slice, level))
        return;
    const TextureDesc& desc = dest->desc;
    if (desc.format == kDepthFormat)
    {
        WriteDepth(*dest, slice, level, data, rowPitch);
        return;
    }

    const UINT subresource = Subresource(desc, slice, level);
    if (desc.kind == TextureKind::Volume && slice > 0)
    {
        const BlockSize block = BlockOf(desc.format);
        const D3D11_BOX box{0,
                            0,
                            slice,
                            AlignUp(LevelSize(desc.width, level), block.width),
                            AlignUp(LevelSize(desc.height, level), block.height),
                            LevelSize(desc.depth, level)};
        m_context->UpdateSubresource(dest->resource.Get(), subresource, &box, data, rowPitch, slicePitch);
        return;
    }
    m_context->UpdateSubresource(dest->resource.Get(), subresource, nullptr, data, rowPitch, slicePitch);
}

// Takes rows of R32_FLOAT, as ReadTexture gives, and zeroes the stencil.
void D3D11Backend::WriteDepth(const Texture& texture, uint32_t slice, uint32_t level, const void* data,
                              uint32_t rowPitch)
{
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (!PrepareStaging(texture) ||
        FAILED(m_context->Map(m_staging.resource.Get(), level, D3D11_MAP_WRITE, 0, &mapped)))
        return;
    const uint32_t width = LevelSize(texture.desc.width, level);
    const uint32_t height = LevelSize(texture.desc.height, level);
    for (uint32_t y = 0; y < height; ++y)
    {
        const uint8_t* from = static_cast<const uint8_t*>(data) + size_t{y} * rowPitch;
        auto* to = reinterpret_cast<DepthTexel*>(static_cast<uint8_t*>(mapped.pData) + size_t{y} * mapped.RowPitch);
        for (uint32_t x = 0; x < width; ++x)
        {
            DepthTexel texel{};
            std::memcpy(&texel.depth, from + size_t{x} * sizeof(float), sizeof(float));
            to[x] = texel;
        }
    }
    m_context->Unmap(m_staging.resource.Get(), level);
    m_context->CopySubresourceRegion(texture.resource.Get(), Subresource(texture.desc, slice, level), 0, 0, 0,
                                     m_staging.resource.Get(), level, nullptr);
}

void D3D11Backend::WriteBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size)
{
    const Buffer* dest = m_buffers.Find(buffer);
    if (!dest || size == 0 || offset > dest->size || size > dest->size - offset)
        return;
    const D3D11_BOX box{offset, 0, 0, offset + size, 1, 1};
    m_context->UpdateSubresource(dest->object.Get(), 0, &box, data, 0, 0);
}

BufferId D3D11Backend::CreateUploadBuffer(UploadKind kind, uint32_t size)
{
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = size;
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    switch (kind)
    {
    case UploadKind::Constants:
        desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        break;
    case UploadKind::Geometry:
        desc.BindFlags = D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_INDEX_BUFFER;
        break;
    case UploadKind::Raw:
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
        break;
    }
    Buffer buffer;
    buffer.size = size;
    if (FAILED(m_device->CreateBuffer(&desc, nullptr, buffer.object.GetAddressOf())))
        return BufferId::None;
    return m_buffers.Add(std::move(buffer));
}

BufferSlice D3D11Backend::Upload(UploadKind kind, const void* data, uint32_t size)
{
    if (size == 0)
        return {};
    const uint32_t padded = AlignUp(size, kind == UploadKind::Constants ? kConstantAlignment : kGeometryAlignment);
    UploadRing& ring = m_rings[static_cast<size_t>(kind)];
    BufferId id = BufferId::None;
    uint32_t offset = 0;
    if (padded > kUploadBlockSize)
    {
        id = CreateUploadBuffer(kind, padded);
        if (id != BufferId::None)
            ring.oversized.push_back(id);
    }
    else
    {
        if (ring.current < ring.blocks.size() && ring.used + padded > kUploadBlockSize)
        {
            ++ring.current;
            ring.used = 0;
        }
        if (ring.current == ring.blocks.size())
        {
            const BufferId block = CreateUploadBuffer(kind, kUploadBlockSize);
            if (block == BufferId::None)
                return {};
            ring.blocks.push_back(block);
        }
        id = ring.blocks[ring.current];
        offset = ring.used;
        ring.used += padded;
    }

    const Buffer* buffer = m_buffers.Find(id);
    if (!buffer)
        return {};
    // The first slice since a Submit discards the block, which leaves the old contents to the draws already given.
    const D3D11_MAP mode = offset == 0 ? D3D11_MAP_WRITE_DISCARD : D3D11_MAP_WRITE_NO_OVERWRITE;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(m_context->Map(buffer->object.Get(), 0, mode, 0, &mapped)))
        return {};
    uint8_t* out = static_cast<uint8_t*>(mapped.pData) + offset;
    std::memcpy(out, data, size);
    std::memset(out + size, 0, padded - size);
    m_context->Unmap(buffer->object.Get(), 0);
    return {id, offset, size};
}

void D3D11Backend::ResetUploads()
{
    for (UploadRing& ring : m_rings)
    {
        ring.current = 0;
        ring.used = 0;
        for (const BufferId id : ring.oversized)
            m_buffers.Remove(id);
        ring.oversized.clear();
    }
}

// Makes m_staging one slice with all of a texture's levels, since small levels of blocks can't be textures themselves.
bool D3D11Backend::PrepareStaging(const Texture& like)
{
    TextureDesc desc = like.desc;
    desc.target = false;
    if (desc.kind == TextureKind::Cube || desc.kind == TextureKind::Array)
    {
        desc.kind = TextureKind::Flat;
        desc.depth = 1;
    }
    if (m_staging.resource && SameDesc(m_staging.desc, desc))
        return true;
    m_staging = {};
    m_staging.desc = desc;
    return SUCCEEDED(CreateResource(desc, D3D11_USAGE_STAGING, nullptr, m_staging.resource));
}

// Copies a level to m_staging and maps it there, which waits for the GPU. The caller unmaps the same level.
bool D3D11Backend::MapLevel(const Texture& texture, uint32_t slice, uint32_t level, D3D11_MAPPED_SUBRESOURCE& mapped)
{
    if (!PrepareStaging(texture))
        return false;
    m_context->CopySubresourceRegion(m_staging.resource.Get(), level, 0, 0, 0, texture.resource.Get(),
                                     Subresource(texture.desc, slice, level), nullptr);
    if (FAILED(m_context->Map(m_staging.resource.Get(), level, D3D11_MAP_READ, 0, &mapped)))
        return false;
    if (texture.desc.kind == TextureKind::Volume)
        mapped.pData = static_cast<uint8_t*>(mapped.pData) + size_t{slice} * mapped.DepthPitch;
    return true;
}

// Depth comes out as rows of R32_FLOAT, without the stencil.
bool D3D11Backend::ReadTexture(TextureId texture, uint32_t slice, uint32_t level, void* out, uint32_t rowPitch)
{
    const Texture* source = m_textures.Find(texture);
    if (!source || !out || source->desc.samples > 1 || !HasSubresource(source->desc, slice, level))
        return false;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (!MapLevel(*source, slice, level, mapped))
        return false;

    const BlockSize block = BlockOf(source->desc.format);
    const uint32_t width = LevelSize(source->desc.width, level);
    const uint32_t rows = RowCount(block, LevelSize(source->desc.height, level));
    for (uint32_t row = 0; row < rows; ++row)
    {
        const uint8_t* from = static_cast<const uint8_t*>(mapped.pData) + size_t{row} * mapped.RowPitch;
        uint8_t* to = static_cast<uint8_t*>(out) + size_t{row} * rowPitch;
        if (source->desc.format != kDepthFormat)
        {
            std::memcpy(to, from, std::min(RowBytes(block, width), rowPitch));
            continue;
        }
        for (uint32_t x = 0; x < width && (x + 1) * sizeof(float) <= rowPitch; ++x)
            std::memcpy(to + size_t{x} * sizeof(float), from + size_t{x} * sizeof(DepthTexel), sizeof(float));
    }
    m_context->Unmap(m_staging.resource.Get(), level);
    return true;
}

bool D3D11Backend::ReadBuffer(BufferId buffer, uint32_t offset, void* out, uint32_t size)
{
    const Buffer* source = m_buffers.Find(buffer);
    if (!source || offset > source->size || size > source->size - offset)
        return false;
    if (size == 0)
        return true;

    if (m_stagingBufferSize < size)
    {
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = AlignUp(size, 65536u);
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        m_stagingBufferSize = 0;
        if (FAILED(m_device->CreateBuffer(&desc, nullptr, m_stagingBuffer.ReleaseAndGetAddressOf())))
            return false;
        m_stagingBufferSize = desc.ByteWidth;
    }
    const D3D11_BOX box{offset, 0, 0, offset + size, 1, 1};
    m_context->CopySubresourceRegion(m_stagingBuffer.Get(), 0, 0, 0, 0, source->object.Get(), 0, &box);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(m_context->Map(m_stagingBuffer.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
        return false;
    std::memcpy(out, mapped.pData, size);
    m_context->Unmap(m_stagingBuffer.Get(), 0);
    return true;
}

ReadId D3D11Backend::BeginReadTexture(TextureId texture)
{
    const Texture* source = m_textures.Find(texture);
    if (!source || source->desc.kind != TextureKind::Flat || source->desc.samples > 1 ||
        source->desc.format == kDepthFormat)
        return ReadId::None;
    TextureDesc desc = source->desc;
    desc.levels = 1;
    desc.target = false;
    PendingRead read;
    if (FAILED(CreateResource(desc, D3D11_USAGE_STAGING, nullptr, read.staging)))
        return ReadId::None;
    m_context->CopySubresourceRegion(read.staging.Get(), 0, 0, 0, 0, source->resource.Get(), 0, nullptr);
    const BlockSize block = BlockOf(desc.format);
    read.rowBytes = RowBytes(block, desc.width);
    read.rows = RowCount(block, desc.height);
    return m_reads.Add(std::move(read));
}

ReadId D3D11Backend::BeginReadBuffer(BufferId buffer, uint32_t offset, uint32_t size)
{
    const Buffer* source = m_buffers.Find(buffer);
    if (!source || !size || offset > source->size || size > source->size - offset)
        return ReadId::None;
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = size;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Buffer> staging;
    if (FAILED(m_device->CreateBuffer(&desc, nullptr, staging.GetAddressOf())))
        return ReadId::None;
    const D3D11_BOX box{offset, 0, 0, offset + size, 1, 1};
    m_context->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, source->object.Get(), 0, &box);
    PendingRead read;
    read.staging = staging;
    read.rowBytes = size;
    read.rows = 1;
    return m_reads.Add(std::move(read));
}

ReadState D3D11Backend::FinishRead(ReadId read, bool wait, void* out, uint32_t rowPitch)
{
    PendingRead* pending = m_reads.Find(read);
    if (!pending)
        return ReadState::Failed;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT result = m_context->Map(pending->staging.Get(), 0, D3D11_MAP_READ,
                                          wait ? 0 : D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
    if (result == DXGI_ERROR_WAS_STILL_DRAWING)
        return ReadState::Pending;
    if (SUCCEEDED(result))
    {
        for (uint32_t row = 0; row < pending->rows; ++row)
            std::memcpy(static_cast<uint8_t*>(out) + size_t{row} * rowPitch,
                        static_cast<const uint8_t*>(mapped.pData) + size_t{row} * mapped.RowPitch, pending->rowBytes);
        m_context->Unmap(pending->staging.Get(), 0);
    }
    m_reads.Remove(read);
    return SUCCEEDED(result) ? ReadState::Done : ReadState::Failed;
}

void D3D11Backend::DropRead(ReadId read)
{
    m_reads.Remove(read);
}

void D3D11Backend::CopyTexture(TextureId dest, uint32_t destSlice, uint32_t destLevel, uint32_t destX, uint32_t destY,
                               TextureId source, uint32_t sourceSlice, uint32_t sourceLevel, const Rect& rect)
{
    const Texture* to = m_textures.Find(dest);
    const Texture* from = m_textures.Find(source);
    if (!to || !from || !HasSubresource(to->desc, destSlice, destLevel) ||
        !HasSubresource(from->desc, sourceSlice, sourceLevel) || to->desc.samples != from->desc.samples)
        return;

    // What's outside either texture is left out, as copying it would be undefined.
    const int64_t fromWidth = LevelSize(from->desc.width, sourceLevel);
    const int64_t fromHeight = LevelSize(from->desc.height, sourceLevel);
    const int64_t toWidth = LevelSize(to->desc.width, destLevel);
    const int64_t toHeight = LevelSize(to->desc.height, destLevel);
    const int64_t left = std::max<int64_t>(rect.left, 0);
    const int64_t top = std::max<int64_t>(rect.top, 0);
    const int64_t x = destX + (left - rect.left);
    const int64_t y = destY + (top - rect.top);
    const int64_t right = std::min({int64_t{rect.right}, fromWidth, left + toWidth - x});
    const int64_t bottom = std::min({int64_t{rect.bottom}, fromHeight, top + toHeight - y});
    if (left >= right || top >= bottom)
        return;

    if (to->resource == from->resource && destSlice == sourceSlice && destLevel == sourceLevel)
    {
        ++m_draw;
        from = CopyForReading(*from);
        if (!from)
            return;
    }

    const bool volume = from->desc.kind == TextureKind::Volume;
    const BlockSize block = BlockOf(from->desc.format);
    const D3D11_BOX box{static_cast<UINT>(left),
                        static_cast<UINT>(top),
                        volume ? sourceSlice : 0,
                        AlignUp(static_cast<UINT>(right), block.width),
                        AlignUp(static_cast<UINT>(bottom), block.height),
                        volume ? sourceSlice + 1 : 1};
    const UINT outX = static_cast<UINT>(x);
    const UINT outY = static_cast<UINT>(y);
    if (DimensionOf(to->desc.kind) != DimensionOf(from->desc.kind))
    {
        CopyThroughMemory(*to, destSlice, destLevel, outX, outY, *from, sourceSlice, sourceLevel, box);
        return;
    }

    const bool whole = left == 0 && top == 0 && x == 0 && y == 0 && right == fromWidth && bottom == fromHeight &&
                       fromWidth == toWidth && fromHeight == toHeight;
    const UINT destSubresource = Subresource(to->desc, destSlice, destLevel);
    const UINT sourceSubresource = Subresource(from->desc, sourceSlice, sourceLevel);
    if (whole && !volume)
    {
        m_context->CopySubresourceRegion(to->resource.Get(), destSubresource, 0, 0, 0, from->resource.Get(),
                                         sourceSubresource, nullptr);
    }
    else if (from->desc.samples > 1)
    {
        return;
    }
    else if (from->desc.format == kDepthFormat)
    {
        CopyDepthPart(*to, destSlice, destLevel, outX, outY, *from, sourceSlice, sourceLevel, box);
    }
    else
    {
        m_context->CopySubresourceRegion(to->resource.Get(), destSubresource, outX, outY, volume ? destSlice : 0,
                                         from->resource.Get(), sourceSubresource, &box);
    }
}

// The GPU doesn't copy between volumes and other textures.
void D3D11Backend::CopyThroughMemory(const Texture& dest, uint32_t destSlice, uint32_t destLevel, uint32_t destX,
                                     uint32_t destY, const Texture& source, uint32_t sourceSlice,
                                     uint32_t sourceLevel, const D3D11_BOX& box)
{
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (source.desc.samples > 1 || dest.desc.format == kDepthFormat ||
        !MapLevel(source, sourceSlice, sourceLevel, mapped))
        return;
    const BlockSize block = BlockOf(source.desc.format);
    const uint8_t* data = static_cast<const uint8_t*>(mapped.pData) +
                          size_t{box.top / block.height} * mapped.RowPitch +
                          size_t{box.left / block.width} * block.bytes;
    const UINT destFront = dest.desc.kind == TextureKind::Volume ? destSlice : 0;
    const D3D11_BOX out{destX,
                        destY,
                        destFront,
                        destX + (box.right - box.left),
                        destY + (box.bottom - box.top),
                        destFront + 1};
    m_context->UpdateSubresource(dest.resource.Get(), Subresource(dest.desc, destSlice, destLevel), &out, data,
                                 mapped.RowPitch, mapped.DepthPitch);
    m_context->Unmap(m_staging.resource.Get(), sourceLevel);
}

void D3D11Backend::CopyDepthPart(const Texture& dest, uint32_t destSlice, uint32_t destLevel, uint32_t destX,
                                 uint32_t destY, const Texture& source, uint32_t sourceSlice, uint32_t sourceLevel,
                                 const D3D11_BOX& box)
{
    const ComPtr<ID3D11DepthStencilView> target = CreateDepthView(dest, destSlice, 1, destLevel, 0);
    D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
    desc.Format = DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
    desc.Texture2DArray = {sourceLevel, 1, sourceSlice, 1};
    ComPtr<ID3D11ShaderResourceView> depth;
    m_device->CreateShaderResourceView(source.resource.Get(), &desc, depth.GetAddressOf());
    desc.Format = DXGI_FORMAT_X32_TYPELESS_G8X24_UINT;
    ComPtr<ID3D11ShaderResourceView> stencil;
    m_device->CreateShaderResourceView(source.resource.Get(), &desc, stencil.GetAddressOf());
    if (!target || !depth || !stencil)
        return;

    ClearBindings();
    const D3D11_VIEWPORT viewport{static_cast<float>(destX),
                                  static_cast<float>(destY),
                                  static_cast<float>(box.right - box.left),
                                  static_cast<float>(box.bottom - box.top),
                                  0.0f,
                                  1.0f};
    m_context->OMSetRenderTargets(0, nullptr, target.Get());
    m_context->RSSetViewports(1, &viewport);
    m_context->RSSetState(m_copyRaster.Get());
    m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_context->VSSetShader(m_copyVertex.Get(), nullptr, 0);
    ID3D11ShaderResourceView* const views[]{depth.Get(), stencil.Get()};
    m_context->PSSetShaderResources(0, 2, views);
    for (uint32_t pass = 0; pass < m_copyStates.size(); ++pass)
    {
        const DepthCopyConstants constants{
            {static_cast<int32_t>(box.left) - static_cast<int32_t>(destX),
             static_cast<int32_t>(box.top) - static_cast<int32_t>(destY)},
            pass == 0 ? 0 : 1u << (pass - 1),
            0};
        const BufferSlice slice = Upload(UploadKind::Constants, &constants, sizeof(constants));
        const Buffer* buffer = m_buffers.Find(slice.buffer);
        if (!buffer)
            break;
        ID3D11Buffer* const object = buffer->object.Get();
        const UINT first = slice.offset / kConstantSize;
        const UINT count = kConstantAlignment / kConstantSize;
        m_context->PSSetConstantBuffers1(0, 1, &object, &first, &count);
        m_context->PSSetShader(pass == 0 ? m_copyDepth.Get() : m_copyStencil.Get(), nullptr, 0);
        m_context->OMSetDepthStencilState(m_copyStates[pass].Get(), pass == 0 ? 0u : 0xFFu);
        m_context->Draw(3, 0);
    }
    ClearBindings();
}

void D3D11Backend::ResolveTexture(TextureId dest, TextureId source)
{
    const Texture* to = m_textures.Find(dest);
    const Texture* from = m_textures.Find(source);
    if (to && from && from->desc.samples > 1)
        m_context->ResolveSubresource(to->resource.Get(), 0, from->resource.Get(), 0,
                                      static_cast<DXGI_FORMAT>(to->desc.format));
}

void D3D11Backend::ClearColor(TextureId target, const float (&color)[4])
{
    const Texture* texture = m_textures.Find(target);
    if (texture && texture->color)
        m_context->ClearRenderTargetView(texture->color.Get(), color);
}

void D3D11Backend::ClearDepth(TextureId target, bool clearDepth, bool clearStencil, float depth, uint8_t stencil)
{
    const Texture* texture = m_textures.Find(target);
    const UINT flags = (clearDepth ? D3D11_CLEAR_DEPTH : 0u) | (clearStencil ? D3D11_CLEAR_STENCIL : 0u);
    if (texture && texture->depth && flags)
        m_context->ClearDepthStencilView(texture->depth.Get(), flags, std::clamp(depth, 0.0f, 1.0f), stencil);
}

Texture* D3D11Backend::CopyForReading(const Texture& source)
{
    TextureCopy* taken = nullptr;
    for (const std::unique_ptr<TextureCopy>& copy : m_textureCopies)
    {
        if (copy->draw == m_draw)
        {
            if (copy->source == &source)
                return &copy->texture;
        }
        else if (SameDesc(copy->texture.desc, source.desc))
        {
            taken = copy.get();
        }
    }
    if (!taken)
    {
        auto copy = std::make_unique<TextureCopy>();
        if (!BuildTexture(source.desc, copy->texture))
            return nullptr;
        taken = m_textureCopies.emplace_back(std::move(copy)).get();
    }
    taken->source = &source;
    taken->draw = m_draw;
    taken->frame = m_frame;
    m_context->CopyResource(taken->texture.resource.Get(), source.resource.Get());
    return &taken->texture;
}

BufferCopy* D3D11Backend::TakeBufferCopy(uint32_t size, const Buffer* source)
{
    BufferCopy* taken = nullptr;
    for (const std::unique_ptr<BufferCopy>& copy : m_bufferCopies)
    {
        if (copy->draw != m_draw && copy->buffer.size == size)
            taken = copy.get();
    }
    if (!taken)
    {
        auto copy = std::make_unique<BufferCopy>();
        if (!BuildBuffer(size, copy->buffer))
            return nullptr;
        taken = m_bufferCopies.emplace_back(std::move(copy)).get();
    }
    taken->source = source;
    taken->draw = m_draw;
    taken->frame = m_frame;
    return taken;
}

// The buffer itself, or a copy of the slice from before the draw at the same offset if the draw writes to the buffer.
Buffer* D3D11Backend::Readable(Buffer& buffer, const BufferSlice& slice, const Outputs& outputs)
{
    if (!outputs.WritesMemory(buffer.object.Get()))
        return &buffer;
    BufferCopy* found = nullptr;
    for (const std::unique_ptr<BufferCopy>& copy : m_bufferCopies)
    {
        if (copy->draw == m_draw && copy->source == &buffer)
            found = copy.get();
    }
    if (!found)
        found = TakeBufferCopy(buffer.size, &buffer);
    if (!found)
        return nullptr;
    CopyRange(found->buffer, buffer, slice);
    return &found->buffer;
}

void D3D11Backend::CopyRange(const Buffer& dest, const Buffer& source, const BufferSlice& slice)
{
    if (slice.offset >= source.size || slice.size == 0)
        return;
    const D3D11_BOX box{slice.offset, 0, 0, slice.offset + std::min(slice.size, source.size - slice.offset), 1, 1};
    m_context->CopySubresourceRegion(dest.object.Get(), 0, slice.offset, 0, 0, source.object.Get(), 0, &box);
}

// Only between frames, as a draw that's being put together holds plain pointers to what this drops.
void D3D11Backend::TrimCaches()
{
    const auto unused = [this](const auto& copy) { return copy->frame + kCopyLifetime < m_frame; };
    std::erase_if(m_textureCopies, unused);
    std::erase_if(m_bufferCopies, unused);
    const auto trim = [](Buffer& buffer)
    {
        if (buffer.readViews.size() > kMaxCachedViews)
            buffer.readViews.clear();
        if (buffer.writeViews.size() > kMaxCachedViews)
            buffer.writeViews.clear();
    };
    m_buffers.ForEach(trim);
    for (const std::unique_ptr<BufferCopy>& copy : m_bufferCopies)
        trim(copy->buffer);
}

const FixedStates& D3D11Backend::StatesFor(const PipelineState& state)
{
    PipelineState key = state;
    key.vertex = ShaderId::None;
    key.geometry = ShaderId::None;
    key.pixel = ShaderId::None;
    key.layout = LayoutId::None;
    std::fill(std::begin(key.targets), std::end(key.targets), Format{0});
    key.depthTarget = 0;
    key.topology = 0;
    if (m_lastStates && PipelineEqual{}(key, m_lastState))
        return *m_lastStates;
    m_lastState = key;
    const auto [entry, added] = m_states.try_emplace(key);
    FixedStates& states = entry->second;
    m_lastStates = &states;
    if (!added)
        return states;

    // States that are off may hold values that aren't in the enumerations, so those get valid ones.
    D3D11_BLEND_DESC blend{};
    blend.AlphaToCoverageEnable = key.alphaToCoverage != 0;
    blend.IndependentBlendEnable = TRUE;
    for (size_t i = 0; i < std::size(blend.RenderTarget); ++i)
    {
        blend.RenderTarget[i] = {FALSE,           D3D11_BLEND_ONE,  D3D11_BLEND_ZERO,   D3D11_BLEND_OP_ADD,
                                 D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, 0};
        if (i >= kMaxTargets)
            continue;
        const BlendTarget& from = key.blend[i];
        if (from.enable)
        {
            blend.RenderTarget[i] = {TRUE,
                                     static_cast<D3D11_BLEND>(from.source),
                                     static_cast<D3D11_BLEND>(from.dest),
                                     static_cast<D3D11_BLEND_OP>(from.op),
                                     static_cast<D3D11_BLEND>(from.sourceAlpha),
                                     static_cast<D3D11_BLEND>(from.destAlpha),
                                     static_cast<D3D11_BLEND_OP>(from.opAlpha),
                                     0};
        }
        blend.RenderTarget[i].RenderTargetWriteMask =
            static_cast<UINT8>(from.writeMask & D3D11_COLOR_WRITE_ENABLE_ALL);
    }
    m_device->CreateBlendState(&blend, states.blend.GetAddressOf());

    const auto face = [&key](const StencilFace& from) -> D3D11_DEPTH_STENCILOP_DESC
    {
        if (!key.stencilEnable)
            return {D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_COMPARISON_ALWAYS};
        return {static_cast<D3D11_STENCIL_OP>(from.fail), static_cast<D3D11_STENCIL_OP>(from.depthFail),
                static_cast<D3D11_STENCIL_OP>(from.pass), static_cast<D3D11_COMPARISON_FUNC>(from.func)};
    };
    D3D11_DEPTH_STENCIL_DESC depth{};
    depth.DepthEnable = key.depthEnable != 0;
    depth.DepthWriteMask = key.depthWrite ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
    depth.DepthFunc = key.depthEnable ? static_cast<D3D11_COMPARISON_FUNC>(key.depthFunc) : D3D11_COMPARISON_ALWAYS;
    depth.StencilEnable = key.stencilEnable != 0;
    depth.StencilReadMask = key.stencilReadMask;
    depth.StencilWriteMask = key.stencilWriteMask;
    depth.FrontFace = face(key.front);
    depth.BackFace = face(key.back);
    m_device->CreateDepthStencilState(&depth, states.depth.GetAddressOf());

    D3D11_RASTERIZER_DESC raster{};
    raster.FillMode = static_cast<D3D11_FILL_MODE>(key.fill);
    raster.CullMode = static_cast<D3D11_CULL_MODE>(key.cull);
    raster.FrontCounterClockwise = FALSE;
    raster.DepthBias = key.depthBias;
    raster.SlopeScaledDepthBias = key.slopeDepthBias;
    raster.DepthClipEnable = TRUE;
    raster.ScissorEnable = TRUE;
    raster.MultisampleEnable = key.samples > 1;
    m_device->CreateRasterizerState(&raster, states.raster.GetAddressOf());
    return states;
}

ID3D11SamplerState* D3D11Backend::SamplerFor(const SamplerState& state)
{
    const auto [entry, added] = m_samplers.try_emplace(state);
    if (!added)
        return entry->second.Get();

    D3D11_SAMPLER_DESC desc{};
    desc.Filter = static_cast<D3D11_FILTER>(state.filter);
    desc.AddressU = static_cast<D3D11_TEXTURE_ADDRESS_MODE>(state.address[0]);
    desc.AddressV = static_cast<D3D11_TEXTURE_ADDRESS_MODE>(state.address[1]);
    desc.AddressW = static_cast<D3D11_TEXTURE_ADDRESS_MODE>(state.address[2]);
    desc.MipLODBias = std::clamp(state.bias, D3D11_MIP_LOD_BIAS_MIN, D3D11_MIP_LOD_BIAS_MAX);
    desc.MaxAnisotropy = std::clamp<UINT>(state.anisotropy, 1, D3D11_REQ_MAXANISOTROPY);
    desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    const float color = state.border == 2 ? 1.0f : 0.0f;
    desc.BorderColor[0] = color;
    desc.BorderColor[1] = color;
    desc.BorderColor[2] = color;
    desc.BorderColor[3] = state.border == 0 ? 0.0f : 1.0f;
    desc.MinLOD = 0.0f;
    desc.MaxLOD = state.maxLevel == 255 ? D3D11_FLOAT32_MAX : static_cast<float>(state.maxLevel);
    m_device->CreateSamplerState(&desc, entry->second.GetAddressOf());
    return entry->second.Get();
}

Outputs D3D11Backend::CollectOutputs(const DrawCall& draw)
{
    Outputs outputs;
    for (uint32_t i = 0; i < kMaxTargets; ++i)
    {
        const Texture* texture = m_textures.Find(draw.targets[i]);
        if (!texture || !texture->color)
            continue;
        outputs.colors[i] = texture->color.Get();
        outputs.colorResources[i] = texture->resource.Get();
    }

    const Texture* depth = m_textures.Find(draw.depthTarget);
    if (depth && depth->depth)
    {
        // Testing against a depth texture that the shaders read too needs no copy, as long as nothing changes it.
        const bool read = std::any_of(draw.textures.begin(), draw.textures.end(), [&draw](const TextureBinding& binding)
                                      { return binding.texture == draw.depthTarget; });
        const bool readOnly = read && !WritesDepthStencil(draw.pipeline);
        outputs.depth = readOnly ? depth->readOnlyDepth.Get() : depth->depth.Get();
        outputs.depthResource = readOnly ? nullptr : depth->resource.Get();
    }

    for (const RawBinding& binding : draw.memory)
    {
        Buffer* buffer = m_buffers.Find(binding.slice.buffer);
        if (!buffer || binding.slot < kFirstMemorySlot || binding.slot >= kMaxMemorySlot)
            continue;
        // A buffer can only be bound for writing once, so another slot gets a copy that's put back after the draw.
        if (outputs.WritesMemory(buffer->object.Get()))
        {
            BufferCopy* copy = TakeBufferCopy(buffer->size, nullptr);
            if (!copy || binding.slice.offset >= buffer->size)
                continue;
            CopyRange(copy->buffer, *buffer, binding.slice);
            m_writeBacks.push_back({buffer->object.Get(), copy->buffer.object.Get(), binding.slice.offset,
                                    std::min(binding.slice.size, buffer->size - binding.slice.offset)});
            buffer = &copy->buffer;
        }
        const uint32_t index = binding.slot - kFirstMemorySlot;
        outputs.memory[index] = WriteViewOf(*buffer, binding.slice);
        outputs.memoryResources[index] = outputs.memory[index] ? buffer->object.Get() : nullptr;
    }
    return outputs;
}

void D3D11Backend::Want(Stage stage, uint32_t slot, ID3D11ShaderResourceView* view, ID3D11Resource* resource)
{
    if (!view)
        return;
    const uint32_t index = static_cast<uint32_t>(stage);
    m_wanted.push_back({index, slot, view, resource});
    m_wantedSlots[index][slot / kSlotGroupSize] |= uint64_t{1} << (slot % kSlotGroupSize);
}

void D3D11Backend::CollectViews(const DrawCall& draw, const Outputs& outputs)
{
    m_wanted.clear();
    m_wantedSlots = {};
    for (const TextureBinding& binding : draw.textures)
    {
        Texture* texture = m_textures.Find(binding.texture);
        if (!texture || binding.slot >= kMaxTextureSlot)
            continue;
        if (outputs.WritesTexture(texture->resource.Get()))
            texture = CopyForReading(*texture);
        if (texture)
            Want(binding.stage, binding.slot, TextureViewOf(*texture, binding.view, binding.firstLevel),
                 texture->resource.Get());
    }
    for (const RawBinding& binding : draw.raw)
    {
        Buffer* buffer = m_buffers.Find(binding.slice.buffer);
        if (!buffer || binding.slot < kFirstRawSlot || binding.slot >= kMaxRawSlot)
            continue;
        buffer = Readable(*buffer, binding.slice, outputs);
        if (buffer)
            Want(Stage::Vertex, binding.slot, ReadViewOf(*buffer, binding.slice), buffer->object.Get());
    }
}

// Direct3D would unbind inputs that become outputs by itself, but then m_bound would no longer be right.
void D3D11Backend::ReleaseInputs(const Outputs& next)
{
    for (uint32_t stage = 0; stage < kStageCount; ++stage)
    {
        ViewSlots& slots = m_bound.views[stage];
        for (uint32_t group = 0; group < kSlotGroups; ++group)
        {
            for (uint64_t left = slots.used[group]; left; left &= left - 1)
            {
                const uint32_t bit = static_cast<uint32_t>(std::countr_zero(left));
                const uint32_t slot = group * kSlotGroupSize + bit;
                const ID3D11Resource* resource = slots.resources[slot];
                if (!next.WritesTexture(resource) && !next.WritesMemory(resource))
                    continue;
                slots.views[slot] = nullptr;
                slots.resources[slot] = nullptr;
                slots.used[group] &= ~(uint64_t{1} << bit);
                SetViews(stage, slot, 1, &slots.views[slot]);
            }
        }
    }

    VertexStreams& streams = m_bound.streams;
    for (uint32_t i = 0; i < kMaxVertexBuffers; ++i)
    {
        if (!streams.buffers[i] || !next.WritesMemory(streams.buffers[i]))
            continue;
        streams.buffers[i] = nullptr;
        streams.strides[i] = 0;
        streams.offsets[i] = 0;
        m_context->IASetVertexBuffers(i, 1, &streams.buffers[i], &streams.strides[i], &streams.offsets[i]);
    }
    if (m_bound.indices && next.WritesMemory(m_bound.indices))
    {
        m_context->IASetIndexBuffer(nullptr, DXGI_FORMAT_UNKNOWN, 0);
        m_bound.indices = nullptr;
        m_bound.indexFormat = DXGI_FORMAT_UNKNOWN;
        m_bound.indexOffset = 0;
    }
}

void D3D11Backend::BindOutputs(const Outputs& next)
{
    if (next == m_bound.outputs)
        return;
    ReleaseInputs(next);
    m_context->OMSetRenderTargetsAndUnorderedAccessViews(kMaxTargets, next.colors.data(), next.depth, kFirstMemorySlot,
                                                         kMemorySlotCount, next.memory.data(), nullptr);
    m_bound.outputs = next;
}

void D3D11Backend::BindViews()
{
    std::array<std::array<DirtyRange, kSlotGroups>, kStageCount> dirty;
    for (uint32_t stage = 0; stage < kStageCount; ++stage)
    {
        ViewSlots& slots = m_bound.views[stage];
        for (uint32_t group = 0; group < kSlotGroups; ++group)
        {
            for (uint64_t stale = slots.used[group] & ~m_wantedSlots[stage][group]; stale; stale &= stale - 1)
            {
                const uint32_t slot = group * kSlotGroupSize + static_cast<uint32_t>(std::countr_zero(stale));
                slots.views[slot] = nullptr;
                slots.resources[slot] = nullptr;
                dirty[stage][group].Add(slot);
            }
            slots.used[group] = m_wantedSlots[stage][group];
        }
    }
    for (const WantedView& wanted : m_wanted)
    {
        ViewSlots& slots = m_bound.views[wanted.stage];
        if (slots.views[wanted.slot] == wanted.view)
            continue;
        slots.views[wanted.slot] = wanted.view;
        slots.resources[wanted.slot] = wanted.resource;
        dirty[wanted.stage][wanted.slot / kSlotGroupSize].Add(wanted.slot);
    }
    for (uint32_t stage = 0; stage < kStageCount; ++stage)
    {
        for (const DirtyRange& range : dirty[stage])
        {
            if (!range.Empty())
                SetViews(stage, range.first, range.Count(), &m_bound.views[stage].views[range.first]);
        }
    }
}

void D3D11Backend::BindSamplers(std::span<const SamplerBinding> samplers)
{
    std::array<SamplerSlots, kStageCount> wanted{};
    for (const SamplerBinding& binding : samplers)
    {
        if (binding.slot < kMaxSamplerSlot)
            wanted[static_cast<size_t>(binding.stage)][binding.slot] = SamplerFor(binding.state);
    }
    for (uint32_t stage = 0; stage < kStageCount; ++stage)
    {
        SamplerSlots& bound = m_bound.samplers[stage];
        DirtyRange dirty;
        for (uint32_t slot = 0; slot < kMaxSamplerSlot; ++slot)
        {
            if (bound[slot] != wanted[stage][slot])
                dirty.Add(slot);
        }
        if (dirty.Empty())
            continue;
        bound = wanted[stage];
        SetSamplers(stage, dirty.first, dirty.Count(), &bound[dirty.first]);
    }
}

void D3D11Backend::BindConstants(const DrawCall& draw)
{
    for (uint32_t stage = 0; stage < kStageCount; ++stage)
    {
        ConstantRanges ranges;
        for (uint32_t slot = 0; slot < kConstantSlots; ++slot)
        {
            const BufferSlice& slice = draw.constants[stage][slot];
            const Buffer* buffer = m_buffers.Find(slice.buffer);
            if (!buffer)
                continue;
            ranges.buffers[slot] = buffer->object.Get();
            ranges.firsts[slot] = slice.offset / kConstantSize;
            ranges.counts[slot] = std::min(AlignUp(slice.size, kConstantAlignment) / kConstantSize, kMaxConstants);
        }
        if (ranges == m_bound.constants[stage])
            continue;
        SetConstants(stage, ranges);
        m_bound.constants[stage] = ranges;
    }
}

void D3D11Backend::BindGeometry(const DrawCall& draw, const VertexStreams& streams, ID3D11Buffer* indices)
{
    VertexStreams& bound = m_bound.streams;
    DirtyRange dirty;
    for (uint32_t i = 0; i < kMaxVertexBuffers; ++i)
    {
        if (bound.buffers[i] != streams.buffers[i] || bound.strides[i] != streams.strides[i] ||
            bound.offsets[i] != streams.offsets[i])
            dirty.Add(i);
    }
    if (!dirty.Empty())
    {
        bound = streams;
        m_context->IASetVertexBuffers(dirty.first, dirty.Count(), &bound.buffers[dirty.first],
                                      &bound.strides[dirty.first], &bound.offsets[dirty.first]);
    }

    const DXGI_FORMAT format = draw.indexSize == 4 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT;
    if (indices && (m_bound.indices != indices || m_bound.indexFormat != format ||
                    m_bound.indexOffset != draw.indices.offset))
    {
        m_context->IASetIndexBuffer(indices, format, draw.indices.offset);
        m_bound.indices = indices;
        m_bound.indexFormat = format;
        m_bound.indexOffset = draw.indices.offset;
    }
}

void D3D11Backend::BindStates(const DrawCall& draw)
{
    const PipelineState& pipeline = draw.pipeline;
    const auto topology = static_cast<D3D11_PRIMITIVE_TOPOLOGY>(pipeline.topology);
    if (m_bound.topology != topology)
    {
        m_context->IASetPrimitiveTopology(topology);
        m_bound.topology = topology;
    }

    const FixedStates& states = StatesFor(pipeline);
    const std::array<float, 4> factor{draw.blendFactor[0], draw.blendFactor[1], draw.blendFactor[2],
                                      draw.blendFactor[3]};
    if (m_bound.blend != states.blend.Get() || m_bound.blendFactor != factor)
    {
        m_context->OMSetBlendState(states.blend.Get(), factor.data(), D3D11_DEFAULT_SAMPLE_MASK);
        m_bound.blend = states.blend.Get();
        m_bound.blendFactor = factor;
    }
    if (m_bound.depth != states.depth.Get() || m_bound.stencilRef != draw.stencilRef)
    {
        m_context->OMSetDepthStencilState(states.depth.Get(), draw.stencilRef);
        m_bound.depth = states.depth.Get();
        m_bound.stencilRef = draw.stencilRef;
    }
    if (m_bound.raster != states.raster.Get())
    {
        m_context->RSSetState(states.raster.Get());
        m_bound.raster = states.raster.Get();
    }

    // Direct3D drops a viewport whose depths aren't in 0 to 1 and would go on with the last one.
    const D3D11_VIEWPORT viewport{draw.viewport.x,
                                  draw.viewport.y,
                                  draw.viewport.width,
                                  draw.viewport.height,
                                  std::clamp(draw.viewport.minZ, 0.0f, 1.0f),
                                  std::clamp(draw.viewport.maxZ, 0.0f, 1.0f)};
    if (std::memcmp(&viewport, &m_bound.viewport, sizeof(viewport)) != 0)
    {
        m_context->RSSetViewports(1, &viewport);
        m_bound.viewport = viewport;
    }

    const LONG left = std::max<LONG>(draw.scissor.left, 0);
    const LONG top = std::max<LONG>(draw.scissor.top, 0);
    const D3D11_RECT scissor{left, top, std::max<LONG>(draw.scissor.right, left),
                             std::max<LONG>(draw.scissor.bottom, top)};
    if (std::memcmp(&scissor, &m_bound.scissor, sizeof(scissor)) != 0)
    {
        m_context->RSSetScissorRects(1, &scissor);
        m_bound.scissor = scissor;
    }
}

void D3D11Backend::ClearBindings()
{
    m_context->ClearState();
    m_bound = {};
}

void D3D11Backend::SetViews(uint32_t stage, UINT first, UINT count, ID3D11ShaderResourceView* const* views)
{
    switch (static_cast<Stage>(stage))
    {
    case Stage::Vertex:
        m_context->VSSetShaderResources(first, count, views);
        break;
    case Stage::Geometry:
        m_context->GSSetShaderResources(first, count, views);
        break;
    case Stage::Pixel:
        m_context->PSSetShaderResources(first, count, views);
        break;
    }
}

void D3D11Backend::SetSamplers(uint32_t stage, UINT first, UINT count, ID3D11SamplerState* const* samplers)
{
    switch (static_cast<Stage>(stage))
    {
    case Stage::Vertex:
        m_context->VSSetSamplers(first, count, samplers);
        break;
    case Stage::Geometry:
        m_context->GSSetSamplers(first, count, samplers);
        break;
    case Stage::Pixel:
        m_context->PSSetSamplers(first, count, samplers);
        break;
    }
}

void D3D11Backend::SetConstants(uint32_t stage, const ConstantRanges& ranges)
{
    ID3D11Buffer* const* buffers = ranges.buffers.data();
    const UINT* firsts = ranges.firsts.data();
    const UINT* counts = ranges.counts.data();
    switch (static_cast<Stage>(stage))
    {
    case Stage::Vertex:
        m_context->VSSetConstantBuffers1(0, kConstantSlots, buffers, firsts, counts);
        break;
    case Stage::Geometry:
        m_context->GSSetConstantBuffers1(0, kConstantSlots, buffers, firsts, counts);
        break;
    case Stage::Pixel:
        m_context->PSSetConstantBuffers1(0, kConstantSlots, buffers, firsts, counts);
        break;
    }
}

void D3D11Backend::Draw(const DrawCall& draw)
{
    const Shader* vertex = m_shaders.Find(draw.pipeline.vertex);
    const Shader* geometry = m_shaders.Find(draw.pipeline.geometry);
    const Shader* pixel = m_shaders.Find(draw.pipeline.pixel);
    const Layout* layout = m_layouts.Find(draw.pipeline.layout);
    Buffer* indices = m_buffers.Find(draw.indices.buffer);
    const bool indexed = draw.indices.buffer != BufferId::None;
    if (!vertex || !vertex->vertex || draw.count == 0 || (indexed && !indices))
        return;

    // Copies of what's both read and written are made while collecting, before anything is bound.
    ++m_draw;
    m_writeBacks.clear();
    const Outputs outputs = CollectOutputs(draw);
    CollectViews(draw, outputs);
    VertexStreams streams;
    for (uint32_t i = 0; layout && i < kMaxVertexBuffers; ++i)
    {
        if (layout->streams & (1u << i))
            streams.buffers[i] = m_zeros.Get();
    }
    for (const VertexBufferBinding& binding : draw.vertexBuffers)
    {
        if (!layout || binding.slot >= kMaxVertexBuffers || !(layout->streams & (1u << binding.slot)))
            continue;
        Buffer* buffer = m_buffers.Find(binding.slice.buffer);
        if (buffer)
            buffer = Readable(*buffer, binding.slice, outputs);
        if (!buffer)
            continue;
        streams.buffers[binding.slot] = buffer->object.Get();
        streams.strides[binding.slot] = binding.stride;
        streams.offsets[binding.slot] = binding.slice.offset;
    }
    if (indexed)
    {
        indices = Readable(*indices, draw.indices, outputs);
        if (!indices)
            return;
    }

    BindOutputs(outputs);
    BindViews();
    BindSamplers(draw.samplers);
    BindConstants(draw);
    BindGeometry(draw, streams, indexed ? indices->object.Get() : nullptr);
    BindStates(draw);

    ID3D11InputLayout* const layoutObject = layout ? layout->object.Get() : nullptr;
    if (m_bound.layout != layoutObject)
    {
        m_context->IASetInputLayout(layoutObject);
        m_bound.layout = layoutObject;
    }
    if (m_bound.vertex != vertex->vertex.Get())
    {
        m_context->VSSetShader(vertex->vertex.Get(), nullptr, 0);
        m_bound.vertex = vertex->vertex.Get();
    }
    ID3D11GeometryShader* const geometryObject = geometry ? geometry->geometry.Get() : nullptr;
    if (m_bound.geometry != geometryObject)
    {
        m_context->GSSetShader(geometryObject, nullptr, 0);
        m_bound.geometry = geometryObject;
    }
    ID3D11PixelShader* const pixelObject = pixel ? pixel->pixel.Get() : nullptr;
    if (m_bound.pixel != pixelObject)
    {
        m_context->PSSetShader(pixelObject, nullptr, 0);
        m_bound.pixel = pixelObject;
    }

    if (indexed)
        m_context->DrawIndexed(draw.count, draw.first, draw.baseVertex);
    else
        m_context->Draw(draw.count, draw.first);

    for (const WriteBack& back : m_writeBacks)
    {
        const D3D11_BOX box{back.offset, 0, 0, back.offset + back.size, 1, 1};
        m_context->CopySubresourceRegion(back.dest, 0, back.offset, 0, 0, back.source, 0, &box);
    }
}

void D3D11Backend::Submit()
{
    m_context->Flush();
    ResetUploads();
}

void D3D11Backend::WaitIdle()
{
    m_context->End(m_idle.Get());
    BOOL done = FALSE;
    while (m_context->GetData(m_idle.Get(), &done, sizeof(done), 0) == S_FALSE)
        ::SwitchToThread();
}

TextureId D3D11Backend::BackBuffer()
{
    return m_backBuffer;
}

void D3D11Backend::BackBufferSize(uint32_t* width, uint32_t* height)
{
    const Texture* texture = m_textures.Find(m_backBuffer);
    *width = texture ? texture->desc.width : 1;
    *height = texture ? texture->desc.height : 1;
}

void D3D11Backend::Present(uint32_t syncInterval)
{
    BindOutputs({}); // presenting unbinds the image, which m_bound wouldn't know about
    const bool tearing = syncInterval == 0 && (m_swapChainFlags & DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING);
    m_swapChain->Present(std::min(syncInterval, 4u), tearing ? DXGI_PRESENT_ALLOW_TEARING : 0);
    ResetUploads();
    ++m_frame;
    TrimCaches();
}

void D3D11Backend::Resize(uint32_t width, uint32_t height)
{
    // Every reference to the images has to be gone, also those that wait in the context.
    ClearBindings();
    m_textures.Remove(m_backBuffer);
    m_backBuffer = TextureId::None;
    m_context->Flush();
    m_swapChain->ResizeBuffers(0, std::max(width, 1u), std::max(height, 1u), DXGI_FORMAT_UNKNOWN, m_swapChainFlags);
    AcquireBackBuffer();
}
} // namespace

std::unique_ptr<Backend> CreateD3D11Backend(void* window, uint32_t width, uint32_t height, std::string* why)
{
    std::string reason;
    auto backend = std::make_unique<D3D11Backend>();
    if (backend->Initialize(static_cast<HWND>(window), width, height, reason))
        return backend;
    if (why)
        *why = std::move(reason);
    return nullptr;
}
} // namespace render
