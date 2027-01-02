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
#include <atomic>
#include <bit>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "render/command_recorder.h"
#include "render/formats.h"
#include "render/helpers.h"
#include "render/memory_pool.h"
#include "render/picture_device_d3d12.h"
#include "render/pipeline_workers.h"
#include "render/ray_scene_d3d12.h"
#include "render/shader_code.h"
#include "render/slot_map.h"
#include "render/spare_blocks.h"
#include "render/work_clock.h"

namespace render
{
namespace
{
using Microsoft::WRL::ComPtr;
using HeapPool = MemoryPool<ComPtr<ID3D12Heap>>;
using HeapPlace = HeapPool::Place;
using Commands = CommandStream<ID3D12GraphicsCommandList*>;

constexpr uint32_t kFramesInFlight = 3;
constexpr uint32_t kBackBufferCount = 5; // the display has up to 4, and the GPU shouldn't wait for it
constexpr uint32_t kDrawsPerPart = 128; // recorded by one thread, while others do the parts before and after
constexpr uint32_t kProcessorsPerHelper = 4; // that puts draws together
constexpr uint32_t kMostHelpers = 3;

constexpr uint32_t kUploadBlockSize = 8u << 20;
constexpr uint32_t kMostConstantBytes = 4096; // of the game's 256 registers
constexpr size_t kMostIdleSlices = 2; // blocks with slices of the caller's, which stay buffers
constexpr uint64_t kMaxPendingStaging = 256ull << 20; // written between submits before the backend submits by itself
constexpr uint32_t kZerosSize = 65536;                // the most a constant buffer can hold

constexpr uint32_t kRawSlots = kModelVertexSlot - kFirstRawSlot;
constexpr uint32_t kMemorySlots = kMaxMemorySlot - kFirstMemorySlot;
constexpr uint32_t kViewKindCount = static_cast<uint32_t>(ViewKind::StencilMultisample) + 1;

// The shader visible heap starts with tables of nulls for shaders that read nothing, then comes the ring.
constexpr uint32_t kNullTextureTable = 0;
constexpr uint32_t kNullRawTable = kNullTextureTable + kMaxTextureSlot;
constexpr uint32_t kNullMemoryTable = kNullRawTable + kRawSlots;
constexpr uint32_t kRingStart = kNullMemoryTable + kMemorySlots;
constexpr uint32_t kRingSize = 512u << 10;
constexpr uint32_t kMaxDrawDescriptors = 2 * kMaxTextureSlot + kRawSlots + kMemorySlots;
constexpr uint32_t kPartDescriptors = 512; // that a thread takes from the ring at once for its parts
static_assert(kPartDescriptors >= kMaxDrawDescriptors);
constexpr uint32_t kSamplerHeapSize = D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE;
constexpr uint32_t kViewHeapSize = 1024;

// The models' tables come after the ring, one for each place there is for a model. Destroyed ones keep theirs for a while.
constexpr uint32_t kModelPlaces = kMostModels + kMostModels / 10;
constexpr uint32_t kModelTables = kRingStart + kRingSize;
static_assert(kModelTables + kModelPlaces * kMaxModelTextureSlot <= 1000000); // what every graphics card has
constexpr uint32_t kModelsPerBlock = 64; // of upload memory for their constants
constexpr uint32_t kModelConstantBytes = kMostVertexModelConstants + kMostPixelModelConstants;

constexpr uint32_t kRootConstantCount = kStageCount * kConstantSlots;
constexpr uint32_t kModelAddresses = 3;

// The constants of each stage come first, so that stage * kConstantSlots + slot is a parameter. Then what only models
// have: what ModelDraw has, but not for b1 and b2. A pixel shader's textures and samplers are in two tables each.
enum RootParameter : UINT
{
    kRootConstants = 0,
    kRootModelPlace = kRootConstantCount,
    kRootModelVertices,
    kRootModelBones,
    kRootPicture,
    kRootVertexTextures,
    kRootVertexRaw,
    kRootVertexMemory,
    kRootPixelTextures,
    kRootPixelSharedTextures,
    kRootVertexSamplers,
    kRootPixelSamplers,
    kRootPixelSharedSamplers,
    kRootParameterCount,
    // These are only there when the device traces rays, and shaders/ray_scene.hlsli has them in spaces of their own.
    kRootRayScene = kRootParameterCount,
    kRootRaySurfaces,
    kRootRayPositions,
    kRootRayModels, // all the models' tables
    kRootParameterCountWithRays,
};
constexpr uint32_t kModelVerticesPlace = 10; // in a model's table, for rays: its shaders have no textures there
constexpr uint32_t kModelIndicesPlace = 11;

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

// The flags say what the heap is for: only buffers, or only textures that aren't targets.
ComPtr<ID3D12Heap> MakeHeap(ID3D12Device* device, D3D12_HEAP_FLAGS flags)
{
    D3D12_HEAP_DESC desc = {};
    desc.SizeInBytes = HeapPool::kBlockSize;
    desc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
    desc.Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
    // Whatever goes there is written whole, but older versions of Windows insist on zeros.
    desc.Flags = flags | D3D12_HEAP_FLAG_CREATE_NOT_ZEROED;
    ComPtr<ID3D12Heap> heap;
    if (SUCCEEDED(device->CreateHeap(&desc, IID_PPV_ARGS(&heap))))
        return heap;
    desc.Flags = flags;
    device->CreateHeap(&desc, IID_PPV_ARGS(&heap));
    return heap;
}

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
    uint32_t components;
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
    bool isModels = false; // models read it without looking at its state

    std::unique_ptr<Texture> saved;  // as it was when a picture began
    uint64_t picture = 0;            // the last one it was used in, and its place in pictureTextures_
    size_t pictureIndex = 0;
    std::atomic<uint64_t> readIn{0}; // the last picture that read it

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

// Buffers go back to the common state after each submit, so the state only counts for the list it was set in.
struct BufferUse
{
    uint32_t list; // the lowest bits of its serial
    uint32_t state : 31;
    uint32_t promoted : 1;
};
static_assert(sizeof(BufferUse) == sizeof(uint64_t));

struct Buffer
{
    ComPtr<ID3D12Resource> resource;
    HeapPlace place;
    D3D12_GPU_VIRTUAL_ADDRESS address = 0;
    uint32_t size = 0;
    bool fixed = false;  // always readable, never written by the GPU's draws
    bool upload = false; // one of those that's for uploads

    // What the CPU writes, when resource is the GPU's own copy, and the range of it that draws read since the last submit.
    ComPtr<ID3D12Resource> source;
    std::atomic<uint32_t> readFrom{UINT32_MAX};
    std::atomic<uint32_t> readTo{0};

    std::atomic<BufferUse> use{BufferUse{}};
    uint32_t copiedFrom = 0; // the range copied to since the last barrier
    uint32_t copiedTo = 0;

    // Descriptors of the parts that draws have read as raw memory, as copying one is much faster than making it.
    std::unordered_map<uint64_t, View> rawParts; // by offset, above the 32 bits of the size

    std::unique_ptr<Buffer> shadow; // what draws read when they also write the buffer
    uint64_t memoryDraw = 0;       // the last draws that write it, and that it had its barrier for
    uint64_t barrierDraw = 0;

    std::unique_ptr<Buffer> saved; // as it was when a picture began
    uint64_t savedIn = 0;          // the last picture that saved it
};

struct TextureStates
{
    D3D12_RESOURCE_STATES state;
    std::vector<D3D12_RESOURCE_STATES> mixed;

    explicit TextureStates(const Texture& texture) : state(texture.state), mixed(texture.mixed) {}
};

// A texture that changes in the picture being made.
struct PictureTexture
{
    Texture* texture; // null once it's destroyed
    ID3D12Resource* resource;
    uint32_t subresources;
    TextureStates start;
    TextureStates end;
    bool isWritten = false;
    ID3D12Resource* saved = nullptr; // what to put back in it before the picture is drawn again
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
    std::span<const uint8_t> code;

    // What it declares, a bit for each slot; everything when that isn't known.
    uint64_t textures = UINT64_MAX;
    uint64_t raw = UINT64_MAX;
    uint32_t memory = (1u << kMemorySlots) - 1;
    uint32_t samplers = (1u << kMaxSamplerSlot) - 1;
    std::array<ViewKind, kMaxTextureSlot> views{};
    std::vector<ShaderInput> inputs;
    bool isReflected = false; // else those aren't set yet, see ReflectOnce
};

struct UploadBlock
{
    ComPtr<ID3D12Resource> resource;
    ComPtr<ID3D12Resource> local; // the GPU's own copy, for a block of models' constants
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
    std::vector<std::unique_ptr<UploadBlock>> idle; // those with an id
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

// A part of a model with all that its draws need, so that they only have to name it.
struct Model
{
    uint32_t place; // of its table and constants
    D3D12_GPU_VIRTUAL_ADDRESS vertices;
    D3D12_INDEX_BUFFER_VIEW indices;
    D3D12_GPU_VIRTUAL_ADDRESS vertexConstants;
    D3D12_GPU_VIRTUAL_ADDRESS pixelConstants; // 0 when draws bring them
    ShaderId pixel[2];
    bool hasGeneral;
    SamplerKey samplers;
    D3D12_GPU_DESCRIPTOR_HANDLE samplerTable;
    uint64_t samplerHeap; // the serial of the one that the table is in
    uint32_t vertexBytes;
    std::shared_ptr<RayTree> rays; // once it's in a ray scene and nothing bends it
};

// Of the two tables, either all that a DrawCall has or a model's and the shared ones are set. These are for the latter.
struct ModelTables
{
    D3D12_GPU_DESCRIPTOR_HANDLE textures{};
    D3D12_GPU_DESCRIPTOR_HANDLE samplers{};
    TextureTable sharedTextures;
    SamplerTable sharedSamplers;

    void Forget()
    {
        textures = {};
        samplers = {};
        sharedTextures.set = false;
        sharedSamplers.set = false;
    }
};

struct BoundTables
{
    TextureTable vertexTextures;
    TextureTable pixelTextures;
    RawTable<kRawSlots> raw;
    RawTable<kMemorySlots> memory;
    SamplerTable vertexSamplers;
    SamplerTable pixelSamplers;
    ModelTables models;
};

// What the Direct3D list has set. No resource or pipeline in it can go away before the list has finished.
struct Bound
{
    bool started = false; // whether a draw has set all of it but the vertex buffers
    bool hasVertexBuffers = false;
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
    std::array<D3D12_GPU_VIRTUAL_ADDRESS, kRootConstantCount + kModelAddresses> addresses{}; // by root parameter
    BoundTables tables;
};

// A part of the list whose draws are put together apart from it, while others do the same. It doesn't change any
// resource: what those need goes ahead of it.
struct ListPart
{
    Commands commands;
    std::vector<Texture*> textures; // to be readable by shaders
    std::vector<std::pair<Buffer*, D3D12_RESOURCE_STATES>> buffers;
    uint32_t draws = 0;
    uint32_t drawsLeftOut = 0;
    bool failed = false; // it has a draw that can only be done in the list itself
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

// Direct3D 12's numbers for them are PackComponents' own.
UINT ComponentMapping(uint32_t components)
{
    return D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(UnpackComponent(components, 0), UnpackComponent(components, 1),
                                                   UnpackComponent(components, 2), UnpackComponent(components, 3));
}

D3D12_SHADER_RESOURCE_VIEW_DESC ShaderViewDesc(Format format, ViewKind kind, uint32_t firstLevel, uint32_t levels,
                                               uint32_t layers, uint32_t components)
{
    const bool stencil = kind == ViewKind::Stencil || kind == ViewKind::StencilMultisample;

    D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
    desc.Shader4ComponentMapping = ComponentMapping(components);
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
    const ShaderCodeUse use(shader.code);
    ComPtr<ID3D11ShaderReflection> reflection;
    D3D11_SHADER_DESC desc = {};
    if (FAILED(D3DReflect(shader.code.data(), shader.code.size(), IID_PPV_ARGS(&reflection))) ||
        FAILED(reflection->GetDesc(&desc)))
    {
        // It's one of those for rays, where only the pixel shader reads anything.
        if (shader.stage == Stage::Vertex)
            shader.textures = shader.raw = shader.memory = shader.samplers = 0;
        return;
    }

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

// It takes long, and most pixel shaders are only drawn with by models, which don't need it. Any thread can call this.
Shader* ReflectOnce(Shader* shader)
{
    if (!shader)
        return nullptr;
    const std::atomic_ref<bool> isReflected(shader->isReflected);
    if (isReflected.load(std::memory_order_acquire))
        return shader;
    static std::mutex mutex;
    const std::lock_guard lock(mutex);
    if (!isReflected.load(std::memory_order_relaxed))
        Reflect(*shader);
    isReflected.store(true, std::memory_order_release);
    return shader;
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

// On the recorder's threads. Nvidia's driver finishes a pipeline when it's first set, and can crash when another thread
// sets one meanwhile, so each thread's first time with one is alone.
void SetPipeline(ID3D12GraphicsCommandList* list, ID3D12PipelineState* pipeline)
{
    static std::shared_mutex mutex;
    thread_local std::unordered_set<ID3D12PipelineState*> known; // none is released while the thread runs
    if (known.contains(pipeline))
    {
        const std::shared_lock lock(mutex);
        list->SetPipelineState(pipeline);
        return;
    }
    const std::lock_guard lock(mutex);
    list->SetPipelineState(pipeline);
    known.insert(pipeline);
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
    BufferId CreateFixedBuffer(uint32_t size) override;
    void DestroyBuffer(BufferId buffer) override;
    ShaderId CreateShader(Stage stage, std::span<const uint8_t> bytecode) override;
    void DestroyShader(ShaderId shader) override;
    LayoutId CreateLayout(std::span<const LayoutElement> elements, ShaderId shader) override;
    void WarmPixelShaders(ShaderId vertex, std::span<const std::span<const uint8_t>> pixels,
                          uint32_t firstCount) override;
    void HurryPixelShader(std::span<const uint8_t> bytecode, bool isSure) override
    {
        pipelineWorkers_.Hurry(bytecode, isSure);
    }
    void WarmPipeline(const PipelineState& state) override;
    void SetLoads(bool loads) override { pipelineWorkers_.SetLoads(loads); }
    bool KeepsModels() const override { return bindingTier_ != D3D12_RESOURCE_BINDING_TIER_1; }
    ModelId CreateModel(const ModelDesc& desc) override;
    void DestroyModel(ModelId model) override;
    bool TracesRays() const override { return tracesRays_; }
    void BuildRayScene(std::span<const RayInstance> instances, std::span<const RayPlace> places) override;

    void WriteTexture(TextureId texture, uint32_t slice, uint32_t level, const void* data, uint32_t rowPitch,
                      uint32_t slicePitch) override;
    void WriteBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size) override;
    void FillBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size) override;
    BufferSlice Upload(UploadKind kind, const void* data, uint32_t size) override;
    MappedBuffer CreateMappedBuffer(uint32_t size) override;
    uint64_t LastSubmit() const override { return lastFence_; }
    bool HasFinished(uint64_t submit) const override { return IsComplete(submit); }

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
    void Discard(TextureId target) override;

    void Draw(const DrawCall& draw) override { MakeDraw(maker_, draw); }
    void DrawParts(const DrawTargets& targets, uint32_t count, const PartCalls& calls) override;
    uint32_t TakeDrawsLeftOut() override;

    void Submit() override;
    void WaitIdle() override;
    bool ShowsPicturesBetween() const override { return true; }
    void BeginPicture(int64_t time) override;
    uint64_t PicturesShown() const override { return recorder_.Pictures().ShownCount(); }
    CardTimes TakeCardTimes() override { return pictureDevice_.TakeTimes(); }

    TextureId BackBuffer() override { return image_; }
    void BackBufferSize(uint32_t* width, uint32_t* height) override;
    void Present(uint32_t syncInterval, int64_t showAt) override;
    bool ShowsLater() const override { return true; }
    void Resize(uint32_t width, uint32_t height) override;

private:
    using PipelineObject = ComPtr<ID3D12PipelineState>;
    using Pipeline = render::Pipeline<PipelineObject>;
    struct PipelineJob
    {
        PipelineKey key;
        std::array<std::span<const uint8_t>, kStageCount> code;
        std::vector<D3D12_INPUT_ELEMENT_DESC> layout;
    };
    using PipelineMap = std::unordered_map<PipelineKey, Pipeline, BytesHash<PipelineKey>, BytesEqual<PipelineKey>>;
    using SamplerMap = std::unordered_map<SamplerKey, D3D12_GPU_DESCRIPTOR_HANDLE, BytesHash<SamplerKey>,
                                          BytesEqual<SamplerKey>>;

    // The pipelines that models are drawn with, found by their states' index here and their pixel shader. Ready ones only.
    struct ModelPipelines
    {
        std::vector<PipelineState> states;
        std::unordered_map<uint64_t, ID3D12PipelineState*> pipelines;
    };

    // What a model needs set for it, for those that need the same to come in a row.
    struct ModelOrder
    {
        ShaderId pixel;
        uint32_t index; // in the DrawCall
        uint64_t samplers;
    };

    struct FoundTargets
    {
        uint32_t count = 0;
        std::array<Texture*, kMaxTargets> colors{};
        Texture* depth = nullptr;
    };

    // What a thread puts draws together with.
    struct Maker
    {
        ListPart* part = nullptr; // or null for the list itself, which only one thread at a time can go on with
        std::array<const Texture*, kMaxTargets + 1> partTargets{};
        Bound bound;
        const PipelineMap::value_type* lastPipeline = nullptr; // a ready one
        ModelPipelines models;
        std::vector<ModelOrder> modelOrder;
        std::array<D3D12_CPU_DESCRIPTOR_HANDLE, kMaxDrawDescriptors> copyDest{};
        std::array<D3D12_CPU_DESCRIPTOR_HANDLE, kMaxDrawDescriptors> copySource{};
        uint32_t copyCount = 0;
        uint32_t descriptors = 0; // the first of those it has taken from the ring for its parts
        uint32_t descriptorsLeft = 0;

        bool IsPartTarget(const Texture* texture) const
        {
            return std::find(partTargets.begin(), partTargets.end(), texture) != partTargets.end();
        }
    };

    struct Fenced
    {
        uint64_t fence;
        ComPtr<ID3D12Pageable> object;
        HeapPool* pool;
        HeapPlace place;
    };
    struct FencedView
    {
        uint64_t fence;
        ViewPool* pool;
        View view;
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
    bool CreateImage();

    ComPtr<ID3D12Resource> CreateBufferResource(D3D12_HEAP_TYPE heap, uint64_t size);
    std::unique_ptr<Buffer> MakeBuffer(uint32_t size);
    std::unique_ptr<Texture> MakeTexture(const TextureDesc& desc);
    bool CreateTargetViews(Texture& texture);
    ComPtr<ID3D12DescriptorHeap> CreateVisibleHeap(D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t count);

    // command is called with the command list, on another thread. The resources it uses stay until the list has finished.
    template <typename Command>
    void Record(const Command& command)
    {
        recorded_ = true;
        SetDrawing(false);
        recorder_.Next().Add(command);
    }
    void SetDrawing(bool isDrawing) // for the list's clock, ahead of the first draw or of what isn't one
    {
        if (std::exchange(isDrawing_, isDrawing) != isDrawing)
            recorder_.Next().Add([isDrawing](ID3D12GraphicsCommandList*, const std::byte*) { NoteDraws(isDrawing); });
    }
    Commands& CommandsOf(Maker& maker) { return maker.part ? maker.part->commands : recorder_.Next(); }
    void OpenList();
    void OpenPart();
    void SetHeaps();
    void SetTable(Maker& maker, UINT parameter, D3D12_GPU_DESCRIPTOR_HANDLE table);
    void Flush();
    void Signal();
    bool IsComplete(uint64_t fence) const;
    void WaitFor(uint64_t fence); // without which nothing goes on, so no picture is shown any longer
    void WaitUntilComplete(uint64_t fence);
    uint64_t UseFence() const;
    void Collect();
    void ReclaimRing();
    void Retire(ComPtr<ID3D12Pageable> object, HeapPool* pool = nullptr, const HeapPlace& place = {});
    void RetireView(ViewPool& pool, View& view);
    void RetireTexture(Texture& texture);
    void RetireBuffer(Buffer& buffer);

    std::unique_ptr<UploadBlock> MakeUploadBlock(uint32_t size);
    ComPtr<ID3D12Resource> MakeLocalCopy(const UploadBlock& block); // for what it holds, but still empty
    BufferId AddUploadBuffer(const UploadBlock& block);
    void NoteUploadRead(Buffer& buffer, uint32_t from, uint32_t to) const; // on several threads at once
    void CopyUploads();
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
    bool ReadWithoutBarrier(Buffer& buffer, D3D12_RESOURCE_STATES need) const; // on several threads at once
    void PrepareTextureCopy(Texture& texture, uint32_t subresource);
    void PrepareBufferCopy(Buffer& buffer, uint32_t offset, uint32_t size);
    void CopyBufferPart(ID3D12Resource* dest, uint64_t destOffset, ID3D12Resource* source, uint64_t sourceOffset,
                        uint64_t size);

    Texture* RefreshShadow(Texture& texture);

    // For a picture to be drawn again, all has to be as it was at first. These come before the change they're for.
    PictureTexture& NoteInPicture(Texture& texture);
    void NoteWrite(Texture& texture, bool isWhole); // so that nothing of what was in it is left
    void NoteWrite(Buffer& buffer);
    void NoteRead(Texture& texture) const; // on several threads at once
    PictureDeviceD3D12::Loop MakeLoop();

    // Those with a maker are for a draw being put together. In a part they only look at what several threads use, and
    // set failed when that isn't enough; what they give then isn't to be used.
    bool MakeDraw(Maker& maker, const DrawCall& draw); // false when it failed
    void EndTogether();
    bool MakeModelDraws(Maker& maker, const DrawCall& draw);
    FoundTargets FindTargets(Maker& maker, const DrawCall& draw);
    void SetTargets(Maker& maker, const DrawCall& draw, const FoundTargets& targets, bool depthRead);
    void BindShared(Maker& maker, const DrawCall& draw, const Shader& pixel);
    ID3D12PipelineState* FindModelPipeline(Maker& maker, const DrawCall& draw, uint32_t states, ShaderId pixel,
                                           bool hasGeneral);
    static uint32_t FindModelStates(ModelPipelines& models, const PipelineState& state);
    void OrderModels(const DrawCall& draw, std::vector<ModelOrder>* order);
    void ReturnStrayed();
    bool Grow(std::unique_ptr<Buffer>* buffer, uint64_t size);
    void BindRays(Commands& commands) const;
    View ViewOf(Maker& maker, Texture& texture, const TextureBinding& binding);
    ID3D12PipelineState* FindPipeline(Maker& maker, const PipelineKey& key, bool waits, bool isReplaceable,
                                      bool* isComing);
    std::optional<PipelineJob> MakePipelineJob(const PipelineKey& key) const;
    PipelineObject MakePipeline(const PipelineJob& job) const; // on any thread, like the next
    void WarmPixelShader(std::span<const uint8_t> pixel) const;

    void ReserveDescriptors();
    uint32_t TakeFromRing(uint32_t count);
    uint32_t AllocateDescriptors(Maker& maker, uint32_t count);
    D3D12_CPU_DESCRIPTOR_HANDLE CpuDescriptor(uint32_t index) const;
    D3D12_GPU_DESCRIPTOR_HANDLE GpuDescriptor(uint32_t index) const;
    void QueueDescriptorCopy(Maker& maker, uint32_t index, D3D12_CPU_DESCRIPTOR_HANDLE source) const;

    SamplerKey MakeSamplerKey(const DrawCall& draw, Stage stage, const Shader* shader) const;
    void SwitchSamplerHeap();
    D3D12_GPU_DESCRIPTOR_HANDLE FindSamplers(const SamplerKey& key);
    void BindSamplers(Maker& maker, const DrawCall& draw, const Shader* vertex, const Shader* pixel);

    Buffer* PrepareRead(Maker& maker, const BufferSlice& slice, D3D12_RESOURCE_STATES need, uint32_t* size);
    View RawViewOf(Maker& maker, const RawView& wanted);
    void FillNulls(TextureViews& views, const Shader& shader) const;
    void BindTextures(Maker& maker, UINT parameter, const TextureViews& views, TextureTable& bound);
    template <uint32_t Slots>
    void BindRaw(Maker& maker, UINT parameter, RawTable<Slots>& wanted, uint64_t forced, uint32_t nullTable,
                 RawTable<Slots>& bound);

    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<ID3D12RootSignature> rootSignature_;
    D3D12_RESOURCE_BINDING_TIER bindingTier_ = D3D12_RESOURCE_BINDING_TIER_1;
    uint32_t memorySlots_ = kMemorySlots;

    ComPtr<ID3D12Fence> fence_;
    HANDLE fenceEvent_ = nullptr;
    uint64_t lastFence_ = 0; // the last one signalled
    uint64_t nextFence_ = 1;

    // "The list" is all that's recorded between two submits, in as many Direct3D ones as it takes.
    PictureDeviceD3D12 pictureDevice_;
    CommandRecorder<PictureDeviceD3D12> recorder_;
    uint64_t listSerial_ = 0;
    uint64_t drawSerial_ = 0;
    uint32_t partDraws_ = 0; // in the present Direct3D list
    bool recorded_ = false;  // whether the list has anything worth submitting
    bool isDrawing_ = false; // whether draws are the last it has
    std::vector<D3D12_RESOURCE_BARRIER> barriers_; // empty between calls

    Maker maker_; // the list's own
    std::vector<std::unique_ptr<Maker>> partMakers_; // of the thread that calls and its helpers
    std::vector<ListPart> parts_;                    // kept for their memory
    std::unique_ptr<Helpers> helpers_;

    ComPtr<IDXGISwapChain3> swapChain_;
    UINT swapChainFlags_ = 0;
    TextureId image_ = TextureId::None; // copied to the swap chain's each time it's shown
    uint64_t picture_ = 0;
    bool isInPicture_ = false;
    uint32_t pictureList_ = 0; // the lowest bits of its first list's serial
    std::vector<PictureTexture> pictureTextures_;
    std::vector<PictureDeviceD3D12::Loop::Copy> pictureBuffers_;
    std::array<uint64_t, kFramesInFlight> frameFences_{};
    uint32_t frame_ = 0;

    SlotMap<TextureId, Texture> textures_;
    SlotMap<BufferId, Buffer> buffers_;
    SlotMap<ShaderId, Shader> shaders_;
    SlotMap<ReadId, PendingRead> reads_;
    SlotMap<ModelId, Model> models_;
    std::vector<uint32_t> modelPlaces_;                     // given back
    uint32_t modelPlacesUsed_ = 0;                          // ever
    std::deque<std::pair<uint64_t, uint32_t>> modelGraves_; // places with the fence that frees them
    std::vector<std::unique_ptr<UploadBlock>> modelBlocks_;
    std::vector<Texture*> strayed_; // models' textures that have gone to a state they can't be read in
    bool tracesRays_ = false;
    RaySceneD3D12 rays_;
    std::unique_ptr<Buffer> rayPlaces_; // like the next, what the ray scene has in the graphics card's memory
    std::unique_ptr<Buffer> raySurfaces_;
    std::unique_ptr<Buffer> rayWork_;
    std::unique_ptr<Buffer> rayScratch_;
    std::vector<std::vector<D3D12_INPUT_ELEMENT_DESC>> layouts_;
    PipelineMap pipelines_;
    uint32_t drawsLeftOut_ = 0;
    bool canDrawTogether_ = false;           // whether the last picture with DrawCall::together's had all their pipelines
    std::atomic<bool> hasTogether_{false};   // this one has any
    std::atomic<bool> lacksTogether_{false}; // and not all of their pipelines

    Shader warmVertex_{}; // doesn't change once the workers read it
    PipelineWorkers<PipelineObject, PipelineJob> pipelineWorkers_;
    HeapPool bufferHeaps_;
    HeapPool textureHeaps_;
    std::deque<Fenced> graveyard_;
    std::deque<FencedView> viewGraveyard_;

    std::vector<Buffer*> uploads_; // that the GPU has copies of
    UploadArena slices_;  // the caller's, until Submit
    UploadArena staging_; // copied from, until the list is submitted
    SpareBlocks<UploadBlock> spareBlocks_;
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
    std::mutex ringMutex_; // for ringHead_ while parts are being made

    ComPtr<ID3D12DescriptorHeap> samplerHeap_;
    uint64_t samplerHeapSerial_ = 1;
    uint32_t samplerStep_ = 0;
    uint32_t samplersUsed_ = 0;
    SamplerMap samplerTables_;
    std::deque<FencedHeap> samplerHeaps_; // full ones
};

D3D12Backend::~D3D12Backend()
{
    pipelineWorkers_.Stop();
    if (recorder_.IsStarted())
        D3D12Backend::WaitIdle();
    recorder_.Stop();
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
    using Ranges = std::span<const D3D12_DESCRIPTOR_RANGE>;
    constexpr uint32_t kEndOfShared = kFirstSharedSlot + kSharedSlots;
    const D3D12_DESCRIPTOR_RANGE textures = range(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kMaxTextureSlot, 0);
    const D3D12_DESCRIPTOR_RANGE raw = range(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kRawSlots, kFirstRawSlot);
    const D3D12_DESCRIPTOR_RANGE memory = range(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, memorySlots_, kFirstMemorySlot);
    const D3D12_DESCRIPTOR_RANGE samplers = range(D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, kMaxSamplerSlot, 0);
    D3D12_DESCRIPTOR_RANGE pixelTextures[] = {
        range(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kFirstSharedSlot, 0),
        range(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kMaxTextureSlot - kEndOfShared, kEndOfShared)};
    pixelTextures[1].OffsetInDescriptorsFromTableStart = kEndOfShared;
    const D3D12_DESCRIPTOR_RANGE sharedTextures =
        range(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kSharedSlots, kFirstSharedSlot);
    const D3D12_DESCRIPTOR_RANGE pixelSamplers = range(D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, kFirstSharedSlot, 0);
    const D3D12_DESCRIPTOR_RANGE sharedSamplers =
        range(D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, kSharedSlots, kFirstSharedSlot);
    static_assert(kEndOfShared == kMaxSamplerSlot);

    std::array<D3D12_ROOT_PARAMETER, kRootParameterCountWithRays> parameters = {};
    constexpr D3D12_SHADER_VISIBILITY kStages[kStageCount] = {D3D12_SHADER_VISIBILITY_VERTEX,
                                                              D3D12_SHADER_VISIBILITY_PIXEL};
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
    const auto address = [&](RootParameter index, D3D12_ROOT_PARAMETER_TYPE type, uint32_t slot)
    {
        parameters[index].ParameterType = type;
        parameters[index].Descriptor.ShaderRegister = slot;
        parameters[index].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    };
    address(kRootModelPlace, D3D12_ROOT_PARAMETER_TYPE_CBV, kConstantSlots);
    address(kRootModelVertices, D3D12_ROOT_PARAMETER_TYPE_SRV, kModelVertexSlot);
    address(kRootModelBones, D3D12_ROOT_PARAMETER_TYPE_SRV, kModelBoneSlot);
    address(kRootPicture, D3D12_ROOT_PARAMETER_TYPE_CBV, kConstantSlots + 1);
    const auto table = [&](RootParameter index, Ranges ranges, D3D12_SHADER_VISIBILITY stage)
    {
        parameters[index].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[index].DescriptorTable.NumDescriptorRanges = static_cast<UINT>(ranges.size());
        parameters[index].DescriptorTable.pDescriptorRanges = ranges.data();
        parameters[index].ShaderVisibility = stage;
    };
    table(kRootVertexTextures, {&textures, 1}, D3D12_SHADER_VISIBILITY_VERTEX);
    table(kRootVertexRaw, {&raw, 1}, D3D12_SHADER_VISIBILITY_VERTEX);
    table(kRootVertexMemory, {&memory, 1}, D3D12_SHADER_VISIBILITY_VERTEX);
    table(kRootPixelTextures, pixelTextures, D3D12_SHADER_VISIBILITY_PIXEL);
    table(kRootPixelSharedTextures, {&sharedTextures, 1}, D3D12_SHADER_VISIBILITY_PIXEL);
    table(kRootVertexSamplers, {&samplers, 1}, D3D12_SHADER_VISIBILITY_VERTEX);
    table(kRootPixelSamplers, {&pixelSamplers, 1}, D3D12_SHADER_VISIBILITY_PIXEL);
    table(kRootPixelSharedSamplers, {&sharedSamplers, 1}, D3D12_SHADER_VISIBILITY_PIXEL);
    for (const RootParameter index : {kRootRayScene, kRootRaySurfaces, kRootRayPositions})
    {
        address(index, D3D12_ROOT_PARAMETER_TYPE_SRV, index - kRootRayScene);
        parameters[index].Descriptor.RegisterSpace = 1;
        parameters[index].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    }
    // The same tables, once as the textures that are in them and once as the buffers.
    D3D12_DESCRIPTOR_RANGE rayModels[] = {range(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, UINT_MAX, 0),
                                          range(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, UINT_MAX, 0)};
    rayModels[0].RegisterSpace = 2;
    rayModels[1].RegisterSpace = 3;
    table(kRootRayModels, rayModels, D3D12_SHADER_VISIBILITY_PIXEL);

    // Version 1.0 leaves descriptors and data volatile, which is what the rings and written buffers need.
    D3D12_ROOT_SIGNATURE_DESC desc = {};
    desc.NumParameters = tracesRays_ ? kRootParameterCountWithRays : kRootParameterCount;
    desc.pParameters = parameters.data();
    desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;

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

    const uint32_t modelTables = KeepsModels() ? kModelPlaces * kMaxModelTextureSlot : 0;
    descriptorHeap_ = CreateVisibleHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kModelTables + modelTables);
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
            ShaderViewDesc(DXGI_FORMAT_R8G8B8A8_UNORM, static_cast<ViewKind>(i), 0, 1, 1, 0);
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

bool D3D12Backend::CreateImage()
{
    DXGI_SWAP_CHAIN_DESC1 desc = {};
    if (FAILED(swapChain_->GetDesc1(&desc)))
        return false;
    image_ = CreateTexture({kBackBufferFormat, TextureKind::Flat, desc.Width, desc.Height, 1, 1, 1, true});
    return image_ != TextureId::None;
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
    bufferHeaps_.Init([device = device_.Get()] { return MakeHeap(device, D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS); });
    textureHeaps_.Init([device = device_.Get()]
                       { return MakeHeap(device, D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES); });
    pipelineWorkers_.Init([this](const PipelineJob& job) { return MakePipeline(job); },
                          [this](std::span<const uint8_t> pixel) { WarmPixelShader(pixel); });

    tracesRays_ = KeepsModels() && rays_.Start(device_.Get(), [this](ComPtr<ID3D12Pageable> object)
                                               { Retire(std::move(object)); });
    result = CreateRootSignature();
    if (FAILED(result))
        return Fail(why, "no root signature", result);
    if (!CreateDescriptors())
        return Fail(why, "no descriptor heaps", device_->GetDeviceRemovedReason());

    zeros_ = CreateBufferResource(D3D12_HEAP_TYPE_DEFAULT, kZerosSize); // which is how it starts
    if (!zeros_)
        return Fail(why, "no memory for constants", device_->GetDeviceRemovedReason());
    spareBlocks_.Start([this] { return MakeUploadBlock(kUploadBlockSize); });

    helpers_ = std::make_unique<Helpers>(
        std::clamp(std::thread::hardware_concurrency() / kProcessorsPerHelper, 1u, kMostHelpers));
    for (uint32_t i = 0; i < helpers_->WorkerCount(); ++i)
        partMakers_.push_back(std::make_unique<Maker>());
    if (!pictureDevice_.Start(device_.Get(), queue_.Get(), fence_.Get()) ||
        !recorder_.Start(pictureDevice_, [this] { pipelineWorkers_.NotePicture(); }))
        return Fail(why, "no way to show pictures", device_->GetDeviceRemovedReason());
    OpenList();

    result = CreateSwapChain(factory.Get(), window, width, height);
    if (FAILED(result))
        return Fail(why, "no swap chain for the window", result);
    if (!CreateImage())
        return Fail(why, "no image for the window", device_->GetDeviceRemovedReason());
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
        if (FAILED(device_->CreatePlacedResource(buffer->place.block->heap.Get(), buffer->place.offset, &desc,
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
            FAILED(device_->CreatePlacedResource(texture->place.block->heap.Get(), texture->place.offset, &resource,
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

void D3D12Backend::OpenList()
{
    ++listSerial_;
    OpenPart();
    recorded_ = false;
}

// Goes on in another Direct3D list. The resources' states carry over, as both go to the queue together.
void D3D12Backend::OpenPart()
{
    recorder_.EndPart();
    isDrawing_ = false;
    partDraws_ = 0;
    maker_.bound = {};
    SetHeaps();
    Record(
        [signature = rootSignature_.Get(), left = pictureDevice_.LeftAddress()](ID3D12GraphicsCommandList* list,
                                                                                const std::byte*)
        {
            list->SetGraphicsRootSignature(signature);
            list->SetGraphicsRootConstantBufferView(kRootPicture, left);
        });
}

// Tables set before a change of heaps don't count any more.
void D3D12Backend::SetHeaps()
{
    Record(
        [resources = descriptorHeap_.Get(), samplers = samplerHeap_.Get()](ID3D12GraphicsCommandList* list,
                                                                           const std::byte*)
        {
            ID3D12DescriptorHeap* const heaps[] = {resources, samplers};
            list->SetDescriptorHeaps(static_cast<UINT>(std::size(heaps)), heaps);
        });
    maker_.bound.tables = {};
}

void D3D12Backend::SetTable(Maker& maker, UINT parameter, D3D12_GPU_DESCRIPTOR_HANDLE table)
{
    CommandsOf(maker).Add([parameter, table](ID3D12GraphicsCommandList* list, const std::byte*)
                          { list->SetGraphicsRootDescriptorTable(parameter, table); });
}

// Hands the list to the GPU but, unlike Submit, leaves the caller's upload slices usable.
void D3D12Backend::Flush()
{
    if (!recorded_)
        return;
    CopyUploads();
    recorder_.Submit(nextFence_);
    lastFence_ = nextFence_++;

    ringMarks_.push_back({lastFence_, ringHead_});
    for (const std::unique_ptr<Maker>& maker : partMakers_) // what they took is given back with this list
        maker->descriptorsLeft = 0;
    RetireUploads(staging_, lastFence_);
    stagingPending_ = 0;
    OpenList();
    Collect();
}

void D3D12Backend::Signal()
{
    recorder_.Signal(nextFence_);
    lastFence_ = nextFence_++;
}

bool D3D12Backend::IsComplete(uint64_t fence) const
{
    return fence_->GetCompletedValue() >= fence;
}

void D3D12Backend::WaitFor(uint64_t fence)
{
    if (!IsComplete(fence))
        recorder_.Hurry(fence);
    WaitUntilComplete(fence);
}

void D3D12Backend::WaitUntilComplete(uint64_t fence)
{
    const Waiting waiting;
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
    while (!viewGraveyard_.empty() && IsComplete(viewGraveyard_.front().fence))
    {
        viewGraveyard_.front().pool->Free(viewGraveyard_.front().view);
        viewGraveyard_.pop_front();
    }
    for (; !modelGraves_.empty() && IsComplete(modelGraves_.front().first); modelGraves_.pop_front())
        modelPlaces_.push_back(modelGraves_.front().second);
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

// For a target's descriptor, which the threads that record may not have read yet.
void D3D12Backend::RetireView(ViewPool& pool, View& view)
{
    if (view.serial)
        viewGraveyard_.push_back({UseFence(), &pool, view});
    view = {};
}

// The shaders' descriptors are free at once, since draws copied them.
void D3D12Backend::RetireTexture(Texture& texture)
{
    if (isInPicture_ && texture.picture == picture_)
    {
        PictureTexture& noted = pictureTextures_[texture.pictureIndex];
        noted.end = TextureStates(texture);
        noted.texture = nullptr;
    }
    Retire(std::move(texture.resource), &textureHeaps_, texture.place);
    for (ShaderView& view : texture.views)
        resourceViews_.Free(view.view);
    texture.views.clear();
    ViewPool& pool = texture.desc.format == kDepthFormat ? depthViews_ : targetViews_;
    RetireView(pool, texture.target);
    RetireView(pool, texture.readOnlyDepth);
    if (texture.shadow)
        RetireTexture(*texture.shadow);
    if (texture.saved)
        RetireTexture(*texture.saved);
}

void D3D12Backend::RetireBuffer(Buffer& buffer)
{
    Retire(std::move(buffer.resource), &bufferHeaps_, buffer.place);
    Retire(std::move(buffer.source), nullptr, {});
    for (auto& [part, view] : buffer.rawParts)
        resourceViews_.Free(view);
    buffer.rawParts.clear();
    if (buffer.shadow)
        RetireBuffer(*buffer.shadow);
    if (buffer.saved)
        RetireBuffer(*buffer.saved);
}

std::unique_ptr<UploadBlock> D3D12Backend::MakeUploadBlock(uint32_t size)
{
    auto block = std::make_unique<UploadBlock>();
    // Shaders may load constants past the ones they were given and not use them, so the last ones have room after them.
    block->resource = CreateBufferResource(D3D12_HEAP_TYPE_UPLOAD, uint64_t{size} + kMostConstantBytes);
    const D3D12_RANGE nothing = {};
    void* memory = nullptr;
    if (!block->resource || FAILED(block->resource->Map(0, &nothing, &memory)))
        return nullptr;
    block->memory = static_cast<uint8_t*>(memory);
    block->size = size;
    return block;
}

ComPtr<ID3D12Resource> D3D12Backend::MakeLocalCopy(const UploadBlock& block)
{
    return CreateBufferResource(D3D12_HEAP_TYPE_DEFAULT, uint64_t{block.size} + kMostConstantBytes);
}

void D3D12Backend::NoteUploadRead(Buffer& buffer, uint32_t from, uint32_t to) const
{
    uint32_t before = buffer.readFrom.load(std::memory_order_relaxed);
    while (from < before && !buffer.readFrom.compare_exchange_weak(before, from, std::memory_order_relaxed))
    {
    }
    before = buffer.readTo.load(std::memory_order_relaxed);
    while (to > before && !buffer.readTo.compare_exchange_weak(before, to, std::memory_order_relaxed))
    {
    }
}

// Over the bus once, however often a picture reads it. What's copied again is as it was, as long as anything reads it.
void D3D12Backend::CopyUploads()
{
    for (Buffer* const buffer : uploads_)
    {
        const uint32_t to = buffer->readTo.exchange(0, std::memory_order_relaxed);
        const uint32_t from = buffer->readFrom.exchange(UINT32_MAX, std::memory_order_relaxed);
        if (from >= to)
            continue;
        recorder_.Ahead().Add([dest = buffer->resource.Get(), source = buffer->source.Get(), from,
                               to](ID3D12GraphicsCommandList* list, const std::byte*)
                              { list->CopyBufferRegion(dest, from, source, from, to - from); });
    }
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
        arena.current = spareBlocks_.Take();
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
        block->used = 0;
        if (block->size == kUploadBlockSize && block->id == BufferId::None)
            spareBlocks_.Give(std::move(block));
        else if (block->size == kUploadBlockSize && arena.idle.size() < kMostIdleSlices)
            arena.idle.push_back(std::move(block));
        else if (const std::unique_ptr<Buffer> removed = buffers_.Remove(block->id))
            std::erase(uploads_, removed.get());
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
    static_assert(std::is_trivially_copyable_v<D3D12_RESOURCE_BARRIER>);
    recorded_ = true;
    SetDrawing(false);
    const size_t bytes = barriers_.size() * sizeof(D3D12_RESOURCE_BARRIER);
    std::byte* const copy = recorder_.Next().Add(
        [count = static_cast<UINT>(barriers_.size())](ID3D12GraphicsCommandList* list, const std::byte* barriers)
        { list->ResourceBarrier(count, reinterpret_cast<const D3D12_RESOURCE_BARRIER*>(barriers)); },
        bytes);
    std::memcpy(copy, barriers_.data(), bytes);
    barriers_.clear();
}

void D3D12Backend::UseTexture(Texture& texture, D3D12_RESOURCE_STATES need)
{
    if (texture.mixed.empty() && Holds(texture.state, need))
        return;
    if (isInPicture_)
        NoteInPicture(texture);
    if (texture.mixed.empty())
    {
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
    if (texture.isModels && !Holds(need, kShaderRead))
        strayed_.push_back(&texture);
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
        if (isInPicture_)
            NoteInPicture(texture);
        texture.mixed.assign(texture.SubresourceCount(), texture.state);
        if (texture.isModels)
            strayed_.push_back(&texture);
    }
    D3D12_RESOURCE_STATES& state = texture.mixed[subresource];
    if (Holds(state, need))
        return;
    if (isInPicture_)
        NoteInPicture(texture);
    Transition(texture.resource.Get(), subresource, state, need);
    state = need;
}

// The first use in a list promotes the buffer to what it needs, and more reads can be added to those.
bool D3D12Backend::ReadWithoutBarrier(Buffer& buffer, D3D12_RESOURCE_STATES need) const
{
    if (buffer.fixed)
        return true;
    const auto list = static_cast<uint32_t>(listSerial_);
    BufferUse use = buffer.use.load(std::memory_order_relaxed);
    for (;;)
    {
        const bool isUsed = use.list == list && use.state != D3D12_RESOURCE_STATE_COMMON;
        const auto state = static_cast<D3D12_RESOURCE_STATES>(isUsed ? use.state : 0);
        if (isUsed && Holds(state, need))
            return true;
        if (isUsed && (!use.promoted || (state & ~kBufferRead) != 0))
            return false;
        if (buffer.use.compare_exchange_weak(use, {list, static_cast<uint32_t>(state | need), 1},
                                             std::memory_order_relaxed))
            return true;
    }
}

void D3D12Backend::UseBuffer(Buffer& buffer, D3D12_RESOURCE_STATES need)
{
    const bool reads = (need & ~kBufferRead) == 0;
    if (buffer.fixed || (reads && ReadWithoutBarrier(buffer, need)))
        return;
    const auto list = static_cast<uint32_t>(listSerial_);
    const BufferUse use = buffer.use.load(std::memory_order_relaxed);
    const auto state =
        static_cast<D3D12_RESOURCE_STATES>(use.list == list ? use.state : D3D12_RESOURCE_STATE_COMMON);
    if (state == D3D12_RESOURCE_STATE_COMMON)
    {
        buffer.use.store({list, static_cast<uint32_t>(need), 1}, std::memory_order_relaxed);
        buffer.copiedFrom = buffer.copiedTo = 0;
        return;
    }
    if (Holds(state, need))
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

    const D3D12_RESOURCE_STATES after = reads ? kBufferRead : need;
    Transition(buffer.resource.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, state, after);
    buffer.use.store({list, static_cast<uint32_t>(after), 0}, std::memory_order_relaxed);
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

void D3D12Backend::CopyBufferPart(ID3D12Resource* dest, uint64_t destOffset, ID3D12Resource* source,
                                  uint64_t sourceOffset, uint64_t size)
{
    Record([=](ID3D12GraphicsCommandList* list, const std::byte*)
           { list->CopyBufferRegion(dest, destOffset, source, sourceOffset, size); });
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
    if (const std::unique_ptr<Texture> removed = textures_.Remove(texture))
    {
        if (removed->isModels)
            std::erase(strayed_, removed.get());
        RetireTexture(*removed);
    }
}

// Before draws of models, which only expect their textures to be readable.
void D3D12Backend::ReturnStrayed()
{
    if (strayed_.empty())
        return;
    for (Texture* const texture : std::exchange(strayed_, {}))
        UseTexture(*texture, kShaderRead);
    FlushBarriers();
}

ModelId D3D12Backend::CreateModel(const ModelDesc& desc)
{
    Buffer* const vertices = buffers_.Find(desc.vertices.buffer);
    Buffer* const indices = buffers_.Find(desc.indices.buffer);
    if (!KeepsModels() || !vertices || !indices || desc.vertexConstants.size() > kMostVertexModelConstants ||
        desc.pixelConstants.size() > kMostPixelModelConstants)
        return ModelId::None;
    if (modelPlaces_.empty() && modelPlacesUsed_ == kModelPlaces)
    {
        if (modelGraves_.empty())
            return ModelId::None;
        const uint64_t fence = modelGraves_.front().first;
        if (fence > lastFence_)
            Flush();
        WaitFor(fence);
        Collect();
    }
    if (modelPlaces_.empty())
    {
        if (modelPlacesUsed_ == modelBlocks_.size() * kModelsPerBlock)
        {
            std::unique_ptr<UploadBlock> block = MakeUploadBlock(kModelsPerBlock * kModelConstantBytes);
            if (!block)
                return ModelId::None;
            block->local = MakeLocalCopy(*block);
            modelBlocks_.push_back(std::move(block));
        }
        modelPlaces_.push_back(modelPlacesUsed_++);
    }

    auto model = std::make_unique<Model>();
    model->place = modelPlaces_.back();
    modelPlaces_.pop_back();
    const UploadBlock& block = *modelBlocks_[model->place / kModelsPerBlock];
    const uint32_t offset = model->place % kModelsPerBlock * kModelConstantBytes;
    model->vertexConstants = (block.local ? block.local : block.resource)->GetGPUVirtualAddress() + offset;
    std::memcpy(block.memory + offset, desc.vertexConstants.data(), desc.vertexConstants.size());
    if (!desc.pixelConstants.empty())
    {
        model->pixelConstants = model->vertexConstants + kMostVertexModelConstants;
        std::memcpy(block.memory + offset + kMostVertexModelConstants, desc.pixelConstants.data(),
                    desc.pixelConstants.size());
    }
    if (block.local)
        recorder_.Ahead().Add([dest = block.local.Get(), source = block.resource.Get(),
                               offset](ID3D12GraphicsCommandList* list, const std::byte*)
                              { list->CopyBufferRegion(dest, offset, source, offset, kModelConstantBytes); });

    // They stay readable: what's written to neither has to be looked after when it's drawn.
    constexpr D3D12_RESOURCE_STATES kRead = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER |
                                            D3D12_RESOURCE_STATE_INDEX_BUFFER |
                                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    UseBuffer(*vertices, kRead);
    UseBuffer(*indices, kRead);
    model->vertices = vertices->address + desc.vertices.offset;
    model->vertexBytes = desc.vertices.size;
    model->indices = {indices->address + desc.indices.offset, desc.indices.size,
                      desc.indexSize == 4 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT};
    std::copy(std::begin(desc.pixel), std::end(desc.pixel), model->pixel);
    model->hasGeneral = desc.hasGeneral;

    const uint32_t table = kModelTables + model->place * kMaxModelTextureSlot;
    for (uint32_t i = 0; i < kMaxModelTextureSlot; ++i)
        device_->CopyDescriptorsSimple(1, CpuDescriptor(table + i), nullViews_[static_cast<size_t>(ViewKind::Flat)].handle,
                                       D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    for (const TextureBinding& binding : desc.textures)
    {
        const auto kind = static_cast<size_t>(binding.view);
        if (binding.slot >= kMaxModelTextureSlot || kind >= kViewKindCount)
            continue;
        Texture* const texture = textures_.Find(binding.texture);
        View view = nullViews_[kind];
        if (texture && Fits(texture->desc, binding.view))
        {
            texture->isModels = true;
            UseTexture(*texture, kShaderRead);
            if (const View made = ViewOf(maker_, *texture, binding); made.serial)
                view = made;
        }
        device_->CopyDescriptorsSimple(1, CpuDescriptor(table + binding.slot), view.handle,
                                       D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    }
    if (tracesRays_)
    {
        const D3D12_SHADER_RESOURCE_VIEW_DESC vertexView = RawReadDesc(desc.vertices.offset, desc.vertices.size);
        const D3D12_SHADER_RESOURCE_VIEW_DESC indexView = RawReadDesc(desc.indices.offset, desc.indices.size);
        device_->CreateShaderResourceView(vertices->resource.Get(), &vertexView,
                                          CpuDescriptor(table + kModelVerticesPlace));
        device_->CreateShaderResourceView(indices->resource.Get(), &indexView,
                                          CpuDescriptor(table + kModelIndicesPlace));
    }
    FlushBarriers();

    model->samplers.count = 1;
    model->samplers.states.fill(DefaultSampler());
    for (const SamplerBinding& binding : desc.samplers)
    {
        if (binding.slot >= kFirstSharedSlot)
            continue;
        model->samplers.states[binding.slot] = binding.state;
        model->samplers.states[binding.slot].unused = 0;
        model->samplers.count = std::max(model->samplers.count, binding.slot + 1u);
    }
    model->samplerHeap = 0; // when the heap is full, it's found once the model is drawn
    model->samplerTable = {};
    if (samplersUsed_ + kMaxSamplerSlot <= kSamplerHeapSize || samplerTables_.contains(model->samplers))
    {
        model->samplerTable = FindSamplers(model->samplers);
        model->samplerHeap = samplerHeapSerial_;
    }
    return models_.Add(std::move(model));
}

void D3D12Backend::DestroyModel(ModelId model)
{
    if (const std::unique_ptr<Model> removed = models_.Remove(model))
        modelGraves_.emplace_back(UseFence(), removed->place);
}

// For what's only good for one ray scene, so nothing of the old one is kept.
bool D3D12Backend::Grow(std::unique_ptr<Buffer>* buffer, uint64_t size)
{
    if (*buffer && (*buffer)->size >= size)
        return true;
    if (*buffer)
        RetireBuffer(**buffer);
    constexpr uint64_t kStep = 1ull << 20;
    const uint64_t grown = AlignUp(size + size / 2, kStep);
    *buffer = grown <= UINT32_MAX ? MakeBuffer(static_cast<uint32_t>(grown)) : nullptr;
    return *buffer != nullptr;
}

void D3D12Backend::BuildRayScene(std::span<const RayInstance> instances, std::span<const RayPlace> places)
{
    if (!tracesRays_)
        return;
    rays_.Begin(fence_->GetCompletedValue(), instances.size());
    for (uint32_t number = 0; number < instances.size(); ++number)
    {
        const RayInstance& instance = instances[number];
        Model* const model = models_.Find(instance.model);
        if (!model || instance.firstPlace > places.size() || instance.placeCount > places.size() - instance.firstPlace)
            continue;
        RayBones bones = {0, instance.boneNumbers, instance.boneWeights};
        if (instance.bones.buffer != BufferId::None)
        {
            uint32_t size = 0;
            const Buffer* const buffer =
                PrepareRead(maker_, instance.bones, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, &size);
            if (!buffer)
                continue;
            bones.matrices = buffer->address + instance.bones.offset;
        }
        const RaySurface& surface = instance.surface;
        const uint32_t indexSize = model->indices.Format == DXGI_FORMAT_R32_UINT ? 4 : 2;
        const RayMeshSource mesh = {model->vertices,
                                    model->indices.BufferLocation,
                                    model->vertexBytes,
                                    surface.stride,
                                    surface.wholeFloats,
                                    indexSize,
                                    std::min(instance.count, model->indices.SizeInBytes / indexSize),
                                    surface.copies};
        rays_.Add(number, instance, mesh, bones, model->place * kMaxModelTextureSlot,
                  places.subspan(instance.firstPlace, instance.placeCount), &model->rays);
    }

    const auto placeBytes = static_cast<uint32_t>(rays_.Places().size_bytes());
    const auto surfaceBytes = static_cast<uint32_t>(rays_.Surfaces().size_bytes());
    if (!Grow(&rayPlaces_, placeBytes + 1) || !Grow(&raySurfaces_, surfaceBytes + 1) ||
        !Grow(&rayWork_, rays_.WorkBytes() + 1) || !Grow(&rayScratch_, rays_.ScratchBytes()))
        return;
    const UploadSpace space = AllocateStaging(uint64_t{placeBytes} + surfaceBytes + 1, 16); // which may submit the list
    if (!space.block || !rays_.Finish(rayWork_->address, rayScratch_->address, nextFence_))
        return;
    std::memcpy(space.block->memory + space.offset, rays_.Places().data(), placeBytes);
    std::memcpy(space.block->memory + space.offset + placeBytes, rays_.Surfaces().data(), surfaceBytes);

    UseBuffer(*rayPlaces_, D3D12_RESOURCE_STATE_COPY_DEST);
    UseBuffer(*raySurfaces_, D3D12_RESOURCE_STATE_COPY_DEST);
    UseBuffer(*rayWork_, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    FlushBarriers();
    if (placeBytes)
    {
        CopyBufferPart(rayPlaces_->resource.Get(), 0, space.block->resource.Get(), space.offset, placeBytes);
        CopyBufferPart(raySurfaces_->resource.Get(), 0, space.block->resource.Get(), space.offset + placeBytes,
                       surfaceBytes);
    }

    using List = ID3D12GraphicsCommandList;
    const std::span<const RayDispatch> dispatches = rays_.Dispatches();
    if (!dispatches.empty())
    {
        Record([signature = rays_.Signature(), results = rayWork_->address](List* list, const std::byte*)
               {
                   list->SetComputeRootSignature(signature);
                   list->SetComputeRootUnorderedAccessView(RaySceneD3D12::kRootResults, results);
               });
        for (const RayDispatch& dispatch : dispatches)
            Record(
                [dispatch](List* list, const std::byte*)
                {
                    SetPipeline(list, dispatch.pipeline);
                    list->SetComputeRootShaderResourceView(RaySceneD3D12::kRootSource, dispatch.source);
                    list->SetComputeRootShaderResourceView(RaySceneD3D12::kRootBones, dispatch.bones);
                    list->SetComputeRoot32BitConstants(RaySceneD3D12::kRootConstants, RaySceneD3D12::kConstants,
                                                       dispatch.constants, 0);
                    list->Dispatch(dispatch.groups, 1, 1);
                });
        maker_.bound.pipeline = nullptr;
    }

    // The last frame's rays may still go through the trees that change.
    const auto waitForTrees = [this]
    {
        D3D12_RESOURCE_BARRIER barrier = {};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        barriers_.push_back(barrier);
    };
    UseBuffer(*rayPlaces_, kShaderRead);
    UseBuffer(*raySurfaces_, kShaderRead);
    UseBuffer(*rayWork_, kShaderRead);
    UseBuffer(*rayScratch_, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    waitForTrees();
    FlushBarriers();
    const auto build = [](List* list, const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC& desc)
    {
        ComPtr<ID3D12GraphicsCommandList4> able;
        if (SUCCEEDED(list->QueryInterface(IID_PPV_ARGS(&able))))
            able->BuildRaytracingAccelerationStructure(&desc, 0, nullptr);
    };
    for (const RayBuild& tree : rays_.Builds())
        Record([tree, build](List* list, const std::byte*)
               { build(list, {tree.to, RaySceneD3D12::InputsOf(tree), 0, tree.scratch}); });
    waitForTrees();
    FlushBarriers();
    Record([to = rays_.Address(), places = rayPlaces_->address, count = static_cast<uint32_t>(rays_.Places().size()),
            scratch = rayScratch_->address, build](List* list, const std::byte*)
           { build(list, {to, RaySceneD3D12::InputsOf(places, count), 0, scratch}); });
    waitForTrees();
    FlushBarriers();
}

void D3D12Backend::BindRays(Commands& commands) const
{
    commands.Add([scene = rays_.Address(), surfaces = raySurfaces_->address, positions = rayWork_->address,
                  models = GpuDescriptor(kModelTables)](ID3D12GraphicsCommandList* list, const std::byte*)
                 {
                     list->SetGraphicsRootShaderResourceView(kRootRayScene, scene);
                     list->SetGraphicsRootShaderResourceView(kRootRaySurfaces, surfaces);
                     list->SetGraphicsRootShaderResourceView(kRootRayPositions, positions);
                     list->SetGraphicsRootDescriptorTable(kRootRayModels, models);
                 });
}

BufferId D3D12Backend::CreateBuffer(uint32_t size)
{
    std::unique_ptr<Buffer> buffer = MakeBuffer(size);
    return buffer ? buffers_.Add(std::move(buffer)) : BufferId::None;
}

BufferId D3D12Backend::CreateFixedBuffer(uint32_t size)
{
    std::unique_ptr<Buffer> buffer = MakeBuffer(size);
    if (!buffer)
        return BufferId::None;
    buffer->fixed = true;
    return buffers_.Add(std::move(buffer));
}

void D3D12Backend::DestroyBuffer(BufferId buffer)
{
    const std::unique_ptr<Buffer> removed = buffers_.Remove(buffer);
    if (!removed)
        return;
    if (removed->upload)
        std::erase(uploads_, removed.get());
    RetireBuffer(*removed);
}

ShaderId D3D12Backend::CreateShader(Stage stage, std::span<const uint8_t> bytecode)
{
    if (bytecode.empty())
        return ShaderId::None;
    auto shader = std::make_unique<Shader>();
    shader->stage = stage;
    shader->code = bytecode;
    if (stage != Stage::Pixel)
        ReflectOnce(shader.get());
    return shaders_.Add(std::move(shader));
}

void D3D12Backend::DestroyShader(ShaderId shader)
{
    if (!shaders_.Remove(shader))
        return;
    const auto forget = [](Maker& maker)
    {
        maker.lastPipeline = nullptr;
        maker.models = {};
    };
    forget(maker_);
    for (const std::unique_ptr<Maker>& maker : partMakers_)
        forget(*maker);
    for (auto it = pipelines_.begin(); it != pipelines_.end();)
    {
        const PipelineState& state = it->first.state;
        if (state.vertex == shader || state.pixel == shader)
        {
            pipelineWorkers_.WaitFor(it->second);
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
        Record([dest, source, firstZ](ID3D12GraphicsCommandList* list, const std::byte*)
               { list->CopyTextureRegion(&dest, 0, 0, firstZ, &source, nullptr); });
    }
}

void D3D12Backend::WriteBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size)
{
    Buffer* found = buffers_.Find(buffer);
    if (!found || found->fixed || !data || offset >= found->size)
        return;
    size = std::min(size, found->size - offset);
    if (!size)
        return;
    const UploadSpace space = AllocateStaging(size, 16);
    if (!space.block)
        return;
    std::memcpy(space.block->memory + space.offset, data, size);

    NoteWrite(*found);
    PrepareBufferCopy(*found, offset, size);
    FlushBarriers();
    CopyBufferPart(found->resource.Get(), offset, space.block->resource.Get(), space.offset, size);
}

void D3D12Backend::FillBuffer(BufferId buffer, uint32_t offset, const void* data, uint32_t size)
{
    const Buffer* const found = buffers_.Find(buffer);
    if (!found || !data || !size || offset > found->size || size > found->size - offset)
        return;
    const UploadSpace space = AllocateStaging(size, 16);
    if (!space.block)
        return;
    std::memcpy(space.block->memory + space.offset, data, size);
    recorded_ = true;
    recorder_.Ahead().Add([dest = found->resource.Get(), source = space.block->resource.Get(), offset,
                           from = space.offset, size](ID3D12GraphicsCommandList* list, const std::byte*)
                          { list->CopyBufferRegion(dest, offset, source, from, size); });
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
        space.block->id = AddUploadBuffer(*space.block);
    return {space.block->id, space.offset, size};
}

BufferId D3D12Backend::AddUploadBuffer(const UploadBlock& block)
{
    auto buffer = std::make_unique<Buffer>();
    buffer->resource = MakeLocalCopy(block);
    if (buffer->resource)
    {
        buffer->source = block.resource;
        uploads_.push_back(buffer.get());
    }
    else
        buffer->resource = block.resource;
    buffer->address = buffer->resource->GetGPUVirtualAddress();
    buffer->size = block.size;
    buffer->fixed = buffer->upload = true;
    return buffers_.Add(std::move(buffer));
}

MappedBuffer D3D12Backend::CreateMappedBuffer(uint32_t size)
{
    const std::unique_ptr<UploadBlock> block = MakeUploadBlock(size);
    if (!block)
        return {};
    const BufferId buffer = AddUploadBuffer(*block);
    return {buffer, buffer == BufferId::None ? nullptr : reinterpret_cast<std::byte*>(block->memory)};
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
    const bool isVolume = found->desc.kind == TextureKind::Volume;
    Record([dest, source, box, isVolume](ID3D12GraphicsCommandList* list, const std::byte*)
           { list->CopyTextureRegion(&dest, 0, 0, 0, &source, isVolume ? &box : nullptr); });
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
    CopyBufferPart(readback_.Get(), 0, found->resource.Get(), offset, size);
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
    Record([dest, source](ID3D12GraphicsCommandList* list, const std::byte*)
           { list->CopyTextureRegion(&dest, 0, 0, 0, &source, nullptr); });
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
    CopyBufferPart(read->memory.Get(), 0, found->resource.Get(), offset, size);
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

    NoteRead(texture);
    Texture& shadow = *texture.shadow;
    UseTexture(texture, D3D12_RESOURCE_STATE_COPY_SOURCE);
    UseTexture(shadow, D3D12_RESOURCE_STATE_COPY_DEST);
    FlushBarriers();
    Record([to = shadow.resource.Get(), from = texture.resource.Get()](ID3D12GraphicsCommandList* list, const std::byte*)
           { list->CopyResource(to, from); });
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
    NoteRead(*from);
    NoteWrite(*to, wholeDest && to->desc.kind == TextureKind::Flat && to->desc.levels == 1);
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
        const bool isWhole = wholeSource && !fromVolume;
        Record([=](ID3D12GraphicsCommandList* list, const std::byte*)
               { list->CopyTextureRegion(&destPlace, destX, destY, destZ, &sourcePlace, isWhole ? nullptr : &box); });
    }
}

void D3D12Backend::ResolveTexture(TextureId dest, TextureId source)
{
    Texture* to = textures_.Find(dest);
    Texture* from = textures_.Find(source);
    if (!to || !from || to == from || to->desc.samples > 1 || from->desc.samples <= 1 ||
        from->desc.format == kDepthFormat || to->desc.format != from->desc.format)
        return;
    NoteRead(*from);
    NoteWrite(*to, to->SubresourceCount() == 1);
    UseTexture(*from, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
    UseTexture(*to, D3D12_RESOURCE_STATE_RESOLVE_DEST);
    FlushBarriers();
    Record([dest = to->resource.Get(), source = from->resource.Get(),
            format = static_cast<DXGI_FORMAT>(from->desc.format)](ID3D12GraphicsCommandList* list, const std::byte*)
           { list->ResolveSubresource(dest, 0, source, 0, format); });
}

void D3D12Backend::ClearColor(TextureId target, const float (&color)[4])
{
    Texture* found = textures_.Find(target);
    if (!found || !found->target.serial || found->desc.format == kDepthFormat)
        return;
    NoteWrite(*found, found->desc.levels == 1);
    UseTexture(*found, D3D12_RESOURCE_STATE_RENDER_TARGET);
    FlushBarriers();
    Record([view = found->target.handle, color](ID3D12GraphicsCommandList* list, const std::byte*)
           { list->ClearRenderTargetView(view, color, 0, nullptr); });
}

void D3D12Backend::ClearDepth(TextureId target, bool clearDepth, bool clearStencil, float depth, uint8_t stencil)
{
    Texture* found = textures_.Find(target);
    if (!found || !found->target.serial || found->desc.format != kDepthFormat || (!clearDepth && !clearStencil))
        return;
    D3D12_CLEAR_FLAGS flags = clearDepth ? D3D12_CLEAR_FLAG_DEPTH : D3D12_CLEAR_FLAG_STENCIL;
    if (clearDepth && clearStencil)
        flags |= D3D12_CLEAR_FLAG_STENCIL;
    NoteWrite(*found, clearDepth && clearStencil && found->desc.levels == 1);
    UseTexture(*found, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    FlushBarriers();
    Record([view = found->target.handle, flags, depth, stencil](ID3D12GraphicsCommandList* list, const std::byte*)
           { list->ClearDepthStencilView(view, flags, depth, stencil, 0, nullptr); });
}

void D3D12Backend::Discard(TextureId target)
{
    Texture* const found = textures_.Find(target);
    if (found && found->target.serial)
        NoteWrite(*found, found->desc.levels == 1);
}

View D3D12Backend::ViewOf(Maker& maker, Texture& texture, const TextureBinding& binding)
{
    const uint32_t firstLevel = std::min<uint32_t>(binding.firstLevel, texture.desc.levels - 1);
    for (const ShaderView& view : texture.views)
    {
        if (view.kind == binding.view && view.firstLevel == firstLevel && view.components == binding.components)
            return view.view;
    }
    if (maker.part)
    {
        maker.part->failed = true;
        return {};
    }
    const View view = resourceViews_.Allocate();
    if (view.serial)
    {
        const D3D12_SHADER_RESOURCE_VIEW_DESC desc =
            ShaderViewDesc(texture.desc.format, binding.view, firstLevel, texture.desc.levels - firstLevel, texture.layers,
                           binding.components);
        device_->CreateShaderResourceView(texture.resource.Get(), &desc, view.handle);
        texture.views.push_back({binding.view, firstLevel, binding.components, view});
    }
    return view;
}

// Null with *isComing when it's still being made.
ID3D12PipelineState* D3D12Backend::FindPipeline(Maker& maker, const PipelineKey& key, bool waits, bool isReplaceable,
                                                bool* isComing)
{
    *isComing = false;
    if (maker.lastPipeline && BytesEqual<PipelineKey>()(maker.lastPipeline->first, key))
        return maker.lastPipeline->second.object.Get();
    if (maker.part)
    {
        const auto known = pipelines_.find(key);
        const bool isReady = known != pipelines_.end() && known->second.ready.load(std::memory_order_acquire);
        if (isReady)
        {
            maker.lastPipeline = &*known;
            return known->second.object.Get();
        }
        *isComing = true;
        maker.part->failed |= known == pipelines_.end() || waits;
        return nullptr;
    }
    const auto [found, added] = pipelines_.try_emplace(key);
    std::optional<PipelineJob> job = added ? MakePipelineJob(key) : std::nullopt;
    if (!pipelineWorkers_.Get(found->second, added, std::move(job), isReplaceable, waits))
    {
        *isComing = true;
        return nullptr;
    }
    maker.lastPipeline = &*found;
    return found->second.object.Get();
}

void D3D12Backend::WarmPixelShaders(ShaderId vertex, std::span<const std::span<const uint8_t>> pixels,
                                    uint32_t firstCount)
{
    const Shader* const shader = shaders_.Find(vertex);
    if (!shader || pipelineWorkers_.IsWarming())
        return;
    warmVertex_ = *shader;
    pipelineWorkers_.Warm(pixels, firstCount);
}

void D3D12Backend::WarmPipeline(const PipelineState& state)
{
    bool isComing = false;
    FindPipeline(maker_, {state, static_cast<uint32_t>(D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED)}, false, false,
                 &isComing);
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
    const ShaderCodeUse vertexUse(warmVertex_.code);
    const ShaderCodeUse pixelUse(pixel);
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

std::optional<D3D12Backend::PipelineJob> D3D12Backend::MakePipelineJob(const PipelineKey& key) const
{
    PipelineJob job{key, {}, {}};
    const ShaderId ids[kStageCount] = {key.state.vertex, key.state.pixel};
    for (uint32_t i = 0; i < kStageCount; ++i)
    {
        const Shader* const shader = shaders_.Find(ids[i]);
        if (shader)
            job.code[i] = shader->code;
        else if (ids[i] != ShaderId::None || i == static_cast<uint32_t>(Stage::Vertex))
            return std::nullopt;
    }
    const size_t layout = static_cast<size_t>(key.state.layout);
    if (layout > layouts_.size())
        return std::nullopt;
    if (layout)
        job.layout = layouts_[layout - 1];
    for (D3D12_INPUT_ELEMENT_DESC& element : job.layout)
    {
        if (!key.state.instanced)
            break;
        element.InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA;
        element.InstanceDataStepRate = 1;
    }
    return job;
}

D3D12Backend::PipelineObject D3D12Backend::MakePipeline(const PipelineJob& job) const
{
    const PipelineState& state = job.key.state;
    static_assert(kStageCount == 2);
    const ShaderCodeUse uses[] = {ShaderCodeUse(job.code[0]), ShaderCodeUse(job.code[1])};
    const auto codeOf = [&](Stage stage) -> D3D12_SHADER_BYTECODE
    {
        const std::span<const uint8_t> code = job.code[static_cast<uint32_t>(stage)];
        return {code.empty() ? nullptr : code.data(), code.size()};
    };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
    desc.pRootSignature = rootSignature_.Get();
    desc.VS = codeOf(Stage::Vertex);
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

uint32_t D3D12Backend::AllocateDescriptors(Maker& maker, uint32_t count)
{
    if (!maker.part)
        return TakeFromRing(count);
    if (count > maker.descriptorsLeft)
    {
        const std::lock_guard lock(ringMutex_);
        if (ringHead_ - ringTail_ + 2 * kPartDescriptors > kRingSize)
        {
            maker.part->failed = true;
            return 0;
        }
        maker.descriptors = TakeFromRing(kPartDescriptors);
        maker.descriptorsLeft = kPartDescriptors;
    }
    maker.descriptorsLeft -= count;
    return std::exchange(maker.descriptors, maker.descriptors + count);
}

uint32_t D3D12Backend::TakeFromRing(uint32_t count)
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

void D3D12Backend::QueueDescriptorCopy(Maker& maker, uint32_t index, D3D12_CPU_DESCRIPTOR_HANDLE source) const
{
    maker.copyDest[maker.copyCount] = CpuDescriptor(index);
    maker.copySource[maker.copyCount] = source;
    ++maker.copyCount;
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
    ++samplerHeapSerial_;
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

void D3D12Backend::BindSamplers(Maker& maker, const DrawCall& draw, const Shader* vertex, const Shader* pixel)
{
    BoundTables& tables = maker.bound.tables;
    const SamplerKey keys[] = {MakeSamplerKey(draw, Stage::Vertex, vertex), MakeSamplerKey(draw, Stage::Pixel, pixel)};
    const auto isBound = [](const SamplerTable& table, const SamplerKey& key)
    { return table.set && BytesEqual<SamplerKey>()(table.key, key); };
    if (isBound(tables.vertexSamplers, keys[0]) && isBound(tables.pixelSamplers, keys[1]))
        return;

    if (maker.part && (!samplerTables_.contains(keys[0]) || !samplerTables_.contains(keys[1])))
    {
        maker.part->failed = true;
        return;
    }
    if (samplersUsed_ + 2 * kMaxSamplerSlot > kSamplerHeapSize &&
        (!samplerTables_.contains(keys[0]) || !samplerTables_.contains(keys[1])))
        SwitchSamplerHeap();

    if (!isBound(tables.vertexSamplers, keys[0]))
    {
        tables.vertexSamplers = {true, keys[0], FindSamplers(keys[0])};
        SetTable(maker, kRootVertexSamplers, tables.vertexSamplers.handle);
    }
    if (!isBound(tables.pixelSamplers, keys[1]))
    {
        const D3D12_GPU_DESCRIPTOR_HANDLE table = FindSamplers(keys[1]);
        tables.pixelSamplers = {true, keys[1], table};
        tables.models.Forget();
        SetTable(maker, kRootPixelSamplers, table);
        SetTable(maker, kRootPixelSharedSamplers, {table.ptr + uint64_t{kFirstSharedSlot} * samplerStep_});
    }
}

// The textures and samplers that all of a call's models have in common.
void D3D12Backend::BindShared(Maker& maker, const DrawCall& draw, const Shader& pixel)
{
    ModelTables& tables = maker.bound.tables.models;
    SamplerKey key;
    key.count = kSharedSlots;
    key.states.fill(DefaultSampler());
    for (const SamplerBinding& binding : draw.samplers)
    {
        const uint32_t place = binding.slot - kFirstSharedSlot;
        if (binding.stage != Stage::Pixel || place >= kSharedSlots)
            continue;
        key.states[place] = binding.state;
        key.states[place].unused = 0;
    }
    if (!tables.sharedSamplers.set || !BytesEqual<SamplerKey>()(tables.sharedSamplers.key, key))
    {
        if (maker.part && !samplerTables_.contains(key))
        {
            maker.part->failed = true;
            return;
        }
        maker.bound.tables.pixelSamplers.set = false;
        tables.sharedSamplers = {true, key, FindSamplers(key)};
        SetTable(maker, kRootPixelSharedSamplers, tables.sharedSamplers.handle);
    }

    std::array<View, kSharedSlots> views;
    for (uint32_t i = 0; i < kSharedSlots; ++i)
        views[i] = nullViews_[static_cast<size_t>(pixel.views[kFirstSharedSlot + i])];
    for (const TextureBinding& binding : draw.textures)
    {
        const uint32_t place = binding.slot - kFirstSharedSlot;
        Texture* const texture = textures_.Find(binding.texture);
        if (binding.stage != Stage::Pixel || place >= kSharedSlots || !texture || !Fits(texture->desc, binding.view))
            continue;
        NoteRead(*texture);
        if (!maker.part)
        {
            // Never one of the targets: those hold no shadows while models are drawn with them.
            if (texture->targetDraw == drawSerial_)
                continue;
            UseTexture(*texture, kShaderRead);
        }
        else
        {
            maker.part->failed |= maker.IsPartTarget(texture);
            if (!texture->mixed.empty() || !Holds(texture->state, kShaderRead))
                maker.part->textures.push_back(texture);
        }
        if (const View view = ViewOf(maker, *texture, binding); view.serial)
            views[place] = view;
    }
    TextureTable& bound = tables.sharedTextures;
    bool same = bound.set;
    for (uint32_t i = 0; same && i < kSharedSlots; ++i)
        same = bound.serials[i] == views[i].serial;
    if (same || (maker.part && maker.part->failed))
        return;
    const uint32_t index = AllocateDescriptors(maker, kSharedSlots);
    if (maker.part && maker.part->failed)
        return;
    maker.bound.tables.pixelTextures.set = false;
    bound.set = true;
    for (uint32_t i = 0; i < kSharedSlots; ++i)
    {
        bound.serials[i] = views[i].serial;
        device_->CopyDescriptorsSimple(1, CpuDescriptor(index + i), views[i].handle,
                                       D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    }
    SetTable(maker, kRootPixelSharedTextures, GpuDescriptor(index));
}

// The buffer to read a slice from: a copy if the draw also writes the buffer, and null if there's nothing to read.
Buffer* D3D12Backend::PrepareRead(Maker& maker, const BufferSlice& slice, D3D12_RESOURCE_STATES need, uint32_t* size)
{
    Buffer* buffer = buffers_.Find(slice.buffer);
    *size = buffer && slice.offset < buffer->size ? std::min(slice.size, buffer->size - slice.offset) : 0;
    if (!*size)
        return nullptr;
    if (buffer->source)
        NoteUploadRead(*buffer, slice.offset, std::min(AlignUp(slice.offset + *size, kConstantAlignment), buffer->size));
    if (maker.part)
    {
        if (!ReadWithoutBarrier(*buffer, need))
            maker.part->buffers.emplace_back(buffer, need);
        return buffer;
    }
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
    CopyBufferPart(shadow.resource.Get(), slice.offset, buffer->resource.Get(), slice.offset, *size);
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

void D3D12Backend::BindTextures(Maker& maker, UINT parameter, const TextureViews& views, TextureTable& bound)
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
        index = AllocateDescriptors(maker, count);
    if (maker.part && maker.part->failed)
        return;
    for (uint32_t i = 0; i < count; ++i)
    {
        bound.serials[i] = views.SerialAt(i);
        if (views.Has(i))
            QueueDescriptorCopy(maker, index + i, views.views[i].handle);
        else if (all)
            QueueDescriptorCopy(maker, index + i, nullViews_[static_cast<size_t>(ViewKind::Flat)].handle);
    }
    bound.set = true;
    bound.count = count;
    SetTable(maker, parameter, GpuDescriptor(index));
    if (parameter == kRootPixelTextures)
    {
        maker.bound.tables.models.Forget();
        SetTable(maker, kRootPixelSharedTextures, GpuDescriptor(index + kFirstSharedSlot));
    }
}

// None for what won't be read again, which is all that's in an upload block, and for a buffer read in too many parts.
View D3D12Backend::RawViewOf(Maker& maker, const RawView& wanted)
{
    constexpr size_t kMostParts = 32;
    constexpr size_t kMostFixedParts = 4096; // of the many things in a fixed buffer
    Buffer& buffer = *wanted.buffer;
    if (buffer.upload)
        return {};
    const uint64_t part = uint64_t{wanted.offset} << 32 | wanted.size;
    if (const auto known = buffer.rawParts.find(part); known != buffer.rawParts.end())
        return known->second;
    if (buffer.rawParts.size() >= (buffer.fixed ? kMostFixedParts : kMostParts))
        return {};
    if (maker.part)
    {
        maker.part->failed = true;
        return {};
    }
    const View view = resourceViews_.Allocate();
    if (view.serial)
    {
        const D3D12_SHADER_RESOURCE_VIEW_DESC desc = RawReadDesc(wanted.offset, wanted.size);
        device_->CreateShaderResourceView(wanted.resource, &desc, view.handle);
        buffer.rawParts.emplace(part, view);
    }
    return view;
}

// forced are the slots the hardware wants filled whenever there's a table at all.
template <uint32_t Slots>
void D3D12Backend::BindRaw(Maker& maker, UINT parameter, RawTable<Slots>& wanted, uint64_t forced, uint32_t nullTable,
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
    const uint32_t index = count ? AllocateDescriptors(maker, count) : nullTable;
    if (maker.part && maker.part->failed)
        return;
    for (uint64_t left = wanted.filled; left; left &= left - 1)
    {
        const auto slot = static_cast<uint32_t>(std::countr_zero(left));
        if (!(wanted.viewed >> slot & 1))
        {
            QueueDescriptorCopy(maker, index + slot, writes ? nullMemory_.handle : nullRaw_.handle);
            continue;
        }
        const RawView& view = wanted.views[slot];
        if (writes)
        {
            const D3D12_UNORDERED_ACCESS_VIEW_DESC desc = RawWriteDesc(view.offset, view.size);
            device_->CreateUnorderedAccessView(view.resource, nullptr, &desc, CpuDescriptor(index + slot));
        }
        else if (const View made = RawViewOf(maker, view); made.serial)
            QueueDescriptorCopy(maker, index + slot, made.handle);
        else
        {
            const D3D12_SHADER_RESOURCE_VIEW_DESC desc = RawReadDesc(view.offset, view.size);
            device_->CreateShaderResourceView(view.resource, &desc, CpuDescriptor(index + slot));
        }
    }
    SetTable(maker, parameter, GpuDescriptor(index));
}

// The parts are made at once and then go in the list in order, each behind what its resources need. The ones that can't
// be are drawn one by one, as are the rest once there's a new list or sampler heap, which they weren't made for.
void D3D12Backend::DrawParts(const DrawTargets& targets, uint32_t count, const PartCalls& calls)
{
    const TakeCall draw = [this](const DrawCall& call) { return MakeDraw(maker_, call); };
    if (count == 1)
    {
        calls(0, draw);
        return;
    }

    ReturnStrayed();
    std::array<Texture*, kMaxTargets + 1> textures{};
    for (uint32_t i = 0; i < kMaxTargets; ++i)
        textures[i] = textures_.Find(targets.colors[i]);
    textures[kMaxTargets] = textures_.Find(targets.depth);

    if (parts_.size() < count)
        parts_.resize(count);
    helpers_->Run(count,
                  [&](uint32_t index, uint32_t worker)
                  {
                      Maker& maker = *partMakers_[worker];
                      maker.part = &parts_[index];
                      std::copy(textures.begin(), textures.end(), maker.partTargets.begin());
                      maker.bound = {};
                      calls(index, [&](const DrawCall& call) { return MakeDraw(maker, call); });
                  });

    const uint64_t list = listSerial_;
    const ID3D12DescriptorHeap* const samplers = samplerHeap_.Get();
    for (uint32_t i = 0; i < count; ++i)
    {
        ListPart& part = parts_[i];
        const bool isGood = !part.failed && listSerial_ == list && samplerHeap_.Get() == samplers;
        if (!isGood)
            calls(i, draw);
        else
            drawsLeftOut_ += part.drawsLeftOut;
        if (isGood && !part.commands.IsEmpty())
        {
            if (partDraws_ >= kDrawsPerPart)
                OpenPart();
            for (Texture* const texture : part.textures)
                UseTexture(*texture, kShaderRead);
            for (const auto& [buffer, need] : part.buffers)
                UseBuffer(*buffer, need);
            for (Texture* const texture : textures)
            {
                if (!texture || !texture->target.serial)
                    continue;
                NoteWrite(*texture, false);
                UseTexture(*texture, texture->desc.format == kDepthFormat ? D3D12_RESOURCE_STATE_DEPTH_WRITE
                                                                          : D3D12_RESOURCE_STATE_RENDER_TARGET);
            }
            FlushBarriers();
            SetDrawing(true);
            recorder_.Append(part.commands);
            recorded_ = true;
            partDraws_ += part.draws;
            maker_.bound = {};
        }
        part.commands.Clear();
        part.textures.clear();
        part.buffers.clear();
        part.draws = 0;
        part.drawsLeftOut = 0;
        part.failed = false;
    }
}

D3D12Backend::FoundTargets D3D12Backend::FindTargets(Maker& maker, const DrawCall& draw)
{
    const auto take = [&](Texture* texture)
    {
        if (maker.part)
            maker.part->failed |= !maker.IsPartTarget(texture);
        else
            texture->targetDraw = drawSerial_;
        return texture;
    };
    FoundTargets found;
    for (uint32_t i = 0; i < kMaxTargets; ++i)
    {
        if (!draw.pipeline.targets[i])
            continue;
        found.count = i + 1;
        Texture* const target = textures_.Find(draw.targets[i]);
        if (target && target->target.serial && target->desc.format != kDepthFormat)
            found.colors[i] = take(target);
    }
    Texture* const depth = draw.pipeline.depthTarget ? textures_.Find(draw.depthTarget) : nullptr;
    if (depth && depth->target.serial && depth->desc.format == kDepthFormat)
        found.depth = take(depth);
    return found;
}

// With what else is set next to the targets. It comes after all that the draw reads has been looked after.
void D3D12Backend::SetTargets(Maker& maker, const DrawCall& draw, const FoundTargets& targets, bool depthRead)
{
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE, kMaxTargets> handles{};
    std::array<uint64_t, kMaxTargets> serials{};
    for (uint32_t i = 0; i < targets.count; ++i)
    {
        if (targets.colors[i] && !maker.part)
        {
            NoteWrite(*targets.colors[i], false);
            UseTexture(*targets.colors[i], D3D12_RESOURCE_STATE_RENDER_TARGET);
        }
        const View& view = targets.colors[i] ? targets.colors[i]->target : nullTarget_;
        handles[i] = view.handle;
        serials[i] = view.serial;
    }
    View depthView;
    if (targets.depth)
    {
        if (!maker.part)
        {
            if (!depthRead)
                NoteWrite(*targets.depth, false);
            UseTexture(*targets.depth, depthRead ? D3D12_RESOURCE_STATE_DEPTH_READ | kShaderRead
                                                 : D3D12_RESOURCE_STATE_DEPTH_WRITE);
        }
        depthView = depthRead ? targets.depth->readOnlyDepth : targets.depth->target;
    }
    else if (draw.pipeline.depthTarget)
        depthView = nullDepth_;
    if (!maker.part)
    {
        FlushBarriers();
        recorded_ = true;
    }

    // Until a draw has set all of it, what the list has isn't known: a part goes behind any other.
    using List = ID3D12GraphicsCommandList;
    Commands& commands = CommandsOf(maker);
    Bound& bound = maker.bound;
    const bool isFirst = !bound.started;
    bound.started = true;
    if (isFirst || bound.targetCount != targets.count || bound.targets != serials ||
        bound.depthTarget != depthView.serial)
    {
        bound.targetCount = targets.count;
        bound.targets = serials;
        bound.depthTarget = depthView.serial;
        commands.Add([count = targets.count, handles, depthView](List* list, const std::byte*)
                     { list->OMSetRenderTargets(count, count ? handles.data() : nullptr, FALSE,
                                                depthView.serial ? &depthView.handle : nullptr); });
    }
    if (isFirst || std::memcmp(&bound.viewport, &draw.viewport, sizeof(Viewport)) != 0)
    {
        bound.viewport = draw.viewport;
        const D3D12_VIEWPORT viewport = {draw.viewport.x,
                                         draw.viewport.y,
                                         draw.viewport.width,
                                         draw.viewport.height,
                                         std::clamp(draw.viewport.minZ, 0.0f, 1.0f),
                                         std::clamp(draw.viewport.maxZ, 0.0f, 1.0f)};
        commands.Add([viewport](List* list, const std::byte*) { list->RSSetViewports(1, &viewport); });
    }
    if (isFirst || std::memcmp(&bound.scissor, &draw.scissor, sizeof(Rect)) != 0)
    {
        bound.scissor = draw.scissor;
        const D3D12_RECT scissor = {draw.scissor.left, draw.scissor.top, draw.scissor.right, draw.scissor.bottom};
        commands.Add([scissor](List* list, const std::byte*) { list->RSSetScissorRects(1, &scissor); });
    }
    if (isFirst || std::memcmp(bound.blendFactor.data(), draw.blendFactor, sizeof(draw.blendFactor)) != 0)
    {
        std::memcpy(bound.blendFactor.data(), draw.blendFactor, sizeof(draw.blendFactor));
        commands.Add([factor = bound.blendFactor](List* list, const std::byte*)
                     { list->OMSetBlendFactor(factor.data()); });
    }
    if (isFirst || bound.stencilRef != draw.stencilRef)
    {
        bound.stencilRef = draw.stencilRef;
        commands.Add([reference = draw.stencilRef](List* list, const std::byte*) { list->OMSetStencilRef(reference); });
    }
}

// The pixel shader doesn't count: each model has its own.
uint32_t D3D12Backend::FindModelStates(ModelPipelines& models, const PipelineState& state)
{
    constexpr size_t kMostStates = 1024;
    PipelineState wanted = state;
    wanted.pixel = ShaderId::None;
    for (size_t i = 0; i < models.states.size(); ++i)
    {
        if (BytesEqual<PipelineState>()(models.states[i], wanted))
            return static_cast<uint32_t>(i);
    }
    if (models.states.size() == kMostStates)
        models = {};
    models.states.push_back(wanted);
    return static_cast<uint32_t>(models.states.size() - 1);
}

// Null when it can't be drawn now.
ID3D12PipelineState* D3D12Backend::FindModelPipeline(Maker& maker, const DrawCall& draw, uint32_t states,
                                                     ShaderId pixel, bool hasGeneral)
{
    const uint64_t place = uint64_t{states} << 32 | static_cast<uint32_t>(pixel);
    if (const auto known = maker.models.pipelines.find(place); known != maker.models.pipelines.end())
        return known->second;

    PipelineKey key = {draw.pipeline, static_cast<uint32_t>(D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED)};
    key.state.pixel = pixel;
    const ShaderId general = draw.pipeline.pixel;
    const bool isReplaceable = hasGeneral && general != ShaderId::None && general != pixel;
    bool isComing = false;
    ID3D12PipelineState* pipeline = FindPipeline(maker, key, draw.waits, isReplaceable, &isComing);
    if (!isComing)
    {
        maker.models.pipelines.emplace(place, pipeline);
        return pipeline;
    }
    if (isReplaceable)
    {
        key.state.pixel = general;
        pipeline = FindPipeline(maker, key, draw.waits, false, &isComing);
    }
    if (isComing)
        ++(maker.part ? maker.part->drawsLeftOut : drawsLeftOut_);
    return pipeline;
}

// Solid models look the same in any order, so those with the same shader come together, as changing it costs the GPU
// the most. The alpha test's keep theirs, as it's used for layers that lie on each other.
void D3D12Backend::OrderModels(const DrawCall& draw, std::vector<ModelOrder>* order)
{
    const PipelineState& state = draw.pipeline;
    const bool isSolid = state.pixel != ShaderId::None && state.depthEnable && state.depthWrite &&
                         !state.stencilEnable && !draw.modelsTest &&
                         std::none_of(std::begin(state.blend), std::end(state.blend),
                                      [](const BlendTarget& blend) { return blend.enable != 0; });
    order->clear();
    for (uint32_t i = 0; i < draw.models.size(); ++i)
    {
        const Model* const model = isSolid ? models_.Find(draw.models[i].model) : nullptr;
        order->push_back(model ? ModelOrder{model->pixel[0], i, model->samplerTable.ptr} : ModelOrder{{}, i, 0});
    }
    if (isSolid)
        std::sort(order->begin(), order->end(), [](const ModelOrder& a, const ModelOrder& b)
                  { return std::tie(a.pixel, a.samplers, a.index) < std::tie(b.pixel, b.samplers, b.index); });
}

// Each needs little more than its addresses, as the rest was put in place when the model was made.
bool D3D12Backend::MakeModelDraws(Maker& maker, const DrawCall& draw)
{
    using List = ID3D12GraphicsCommandList;
    struct Address
    {
        UINT parameter;
        D3D12_GPU_VIRTUAL_ADDRESS address;
    };
    struct Command
    {
        ID3D12PipelineState* pipeline; // like the tables and the indices' place, 0 when it's what the list has
        D3D12_GPU_DESCRIPTOR_HANDLE textures;
        D3D12_GPU_DESCRIPTOR_HANDLE samplers;
        D3D12_INDEX_BUFFER_VIEW indices;
        uint32_t addresses;
        uint32_t count;
    };

    ListPart* const part = maker.part;
    if (draw.scissor.left >= draw.scissor.right || draw.scissor.top >= draw.scissor.bottom)
        return true;
    if (part && part->failed)
        return false;

    const auto drawCount = static_cast<uint32_t>(draw.models.size());
    if (part)
        part->draws += drawCount;
    else
    {
        // These may submit the list, so they come before anything of these draws is in it.
        uint32_t samplers = 2 * kMaxSamplerSlot;
        for (const ModelDraw& each : draw.models)
        {
            const Model* const model = models_.Find(each.model);
            if (model && model->samplerHeap != samplerHeapSerial_)
                samplers += model->samplers.count;
        }
        if (samplersUsed_ + samplers > kSamplerHeapSize)
            SwitchSamplerHeap();
        ReserveDescriptors();
        if (partDraws_ >= kDrawsPerPart)
            OpenPart();
        ReturnStrayed();
        partDraws_ += drawCount;
        ++drawSerial_;
    }

    const FoundTargets targets = FindTargets(maker, draw);
    const Shader* const pixel = ReflectOnce(shaders_.Find(draw.pipeline.pixel));
    if (pixel)
        BindShared(maker, draw, *pixel);
    const auto addressOf = [&](const BufferSlice& slice, D3D12_RESOURCE_STATES need)
    {
        uint32_t size = 0;
        const Buffer* const buffer = PrepareRead(maker, slice, need, &size);
        return buffer ? buffer->address + slice.offset : zeros_->GetGPUVirtualAddress();
    };
    constexpr D3D12_RESOURCE_STATES kConstants = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
    constexpr uint32_t kVertexConstants = kRootConstants + static_cast<uint32_t>(Stage::Vertex) * kConstantSlots;
    constexpr uint32_t kPixelConstants = kRootConstants + static_cast<uint32_t>(Stage::Pixel) * kConstantSlots;
    const auto& vertexSlices = draw.constants[static_cast<uint32_t>(Stage::Vertex)];
    const auto& pixelSlices = draw.constants[static_cast<uint32_t>(Stage::Pixel)];

    std::array<Address, kRootConstantCount + kModelAddresses> wanted;
    wanted[0] = {kVertexConstants, addressOf(vertexSlices[0], kConstants)};
    wanted[1] = {kVertexConstants + 1, addressOf(vertexSlices[1], kConstants)};
    uint32_t sharedCount = 2;
    if (pixel)
        wanted[sharedCount++] = {kPixelConstants, addressOf(pixelSlices[0], kConstants)};
    SetTargets(maker, draw, targets, false);
    if (part && part->failed)
        return false;

    Commands& commands = CommandsOf(maker);
    Bound& bound = maker.bound;
    constexpr uint8_t kTopology = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    if (bound.topology != kTopology)
    {
        bound.topology = kTopology;
        commands.Add([](List* list, const std::byte*) { list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); });
    }

    const uint32_t states = FindModelStates(maker.models, draw.pipeline);
    OrderModels(draw, &maker.modelOrder);
    for (const ModelOrder& order : maker.modelOrder)
    {
        const ModelDraw& each = draw.models[order.index];
        Model* const model = models_.Find(each.model);
        if (!model || !each.count)
            continue;
        const ShaderId own = draw.modelsShare ? draw.pipeline.pixel : model->pixel[draw.modelsTest ? 1 : 0];
        ID3D12PipelineState* const pipeline =
            FindModelPipeline(maker, draw, states, pixel ? own : ShaderId::None, model->hasGeneral);
        if (part && part->failed)
            return false;
        if (!pipeline)
            continue;

        uint32_t count = sharedCount;
        wanted[count++] = {kVertexConstants + 2, model->vertexConstants};
        wanted[count++] = {kRootModelPlace, addressOf(each.place, kConstants)};
        wanted[count++] = {kRootModelVertices, model->vertices};
        wanted[count++] = {kRootModelBones, addressOf(each.bones, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)};
        Command command = {};
        if (pixel)
        {
            wanted[count++] = {kPixelConstants + 1, addressOf(each.pixelDraw, kConstants)};
            const bool isOwn = each.pixelConstants.buffer == BufferId::None && !draw.modelsShare;
            wanted[count++] = {kPixelConstants + 2, model->pixelConstants && isOwn
                                                        ? model->pixelConstants
                                                        : addressOf(each.pixelConstants, kConstants)};
            if (model->samplerHeap != samplerHeapSerial_)
            {
                if (part)
                {
                    part->failed = true;
                    return false;
                }
                model->samplerTable = FindSamplers(model->samplers);
                model->samplerHeap = samplerHeapSerial_;
            }
            ModelTables& tables = bound.tables.models;
            const D3D12_GPU_DESCRIPTOR_HANDLE textures =
                GpuDescriptor(kModelTables + model->place * kMaxModelTextureSlot);
            if (tables.textures.ptr != textures.ptr)
            {
                command.textures = tables.textures = textures;
                bound.tables.pixelTextures.set = false;
            }
            if (tables.samplers.ptr != model->samplerTable.ptr)
            {
                command.samplers = tables.samplers = model->samplerTable;
                bound.tables.pixelSamplers.set = false;
            }
        }
        if (!part)
        {
            FlushBarriers();
            SetDrawing(true);
        }

        if (bound.pipeline != pipeline)
            command.pipeline = bound.pipeline = pipeline;
        if (std::memcmp(&bound.indices, &model->indices, sizeof(bound.indices)) != 0)
            command.indices = bound.indices = model->indices;
        command.count = each.count;
        std::array<Address, kRootConstantCount + kModelAddresses> changed;
        for (uint32_t i = 0; i < count; ++i)
        {
            if (bound.addresses[wanted[i].parameter] == wanted[i].address)
                continue;
            bound.addresses[wanted[i].parameter] = wanted[i].address;
            changed[command.addresses++] = wanted[i];
        }
        const size_t bytes = command.addresses * sizeof(Address);
        std::byte* const copy = commands.Add(
            [command](List* list, const std::byte* extra)
            {
                if (command.pipeline)
                    SetPipeline(list, command.pipeline);
                if (command.textures.ptr)
                    list->SetGraphicsRootDescriptorTable(kRootPixelTextures, command.textures);
                if (command.samplers.ptr)
                    list->SetGraphicsRootDescriptorTable(kRootPixelSamplers, command.samplers);
                if (command.indices.BufferLocation)
                    list->IASetIndexBuffer(&command.indices);
                const auto* const addresses = reinterpret_cast<const Address*>(extra);
                for (uint32_t i = 0; i < command.addresses; ++i)
                {
                    const auto [parameter, address] = addresses[i];
                    if (parameter == kRootModelVertices || parameter == kRootModelBones)
                        list->SetGraphicsRootShaderResourceView(parameter, address);
                    else
                        list->SetGraphicsRootConstantBufferView(parameter, address);
                }
                list->DrawIndexedInstanced(command.count, 1, 0, 0, 0);
            },
            bytes);
        std::memcpy(copy, changed.data(), bytes);
    }
    return true;
}

uint32_t D3D12Backend::TakeDrawsLeftOut()
{
    EndTogether();
    return std::exchange(drawsLeftOut_, 0u);
}

// Those that belong together are only asked for until a whole picture's worth of them is there.
void D3D12Backend::EndTogether()
{
    const bool lacksAny = lacksTogether_.exchange(false);
    if (hasTogether_.exchange(false))
        canDrawTogether_ = !lacksAny;
}

bool D3D12Backend::MakeDraw(Maker& maker, const DrawCall& draw)
{
    if (!draw.models.empty())
        return MakeModelDraws(maker, draw);
    ListPart* const part = maker.part;
    const PipelineState& state = draw.pipeline;
    const bool indexed = draw.indices.buffer != BufferId::None;
    if (!draw.count || draw.scissor.left >= draw.scissor.right || draw.scissor.top >= draw.scissor.bottom ||
        (indexed && !buffers_.Find(draw.indices.buffer)))
        return true;
    if (part && (!draw.memory.empty() || draw.tracesRays))
        part->failed = true;
    if (part && part->failed)
        return false;
    if (draw.tracesRays && (!tracesRays_ || !rays_.Address()))
        return true;
    bool isComing = false;
    PipelineKey key = {state, static_cast<uint32_t>(StripCut(draw))};
    const bool isReplaceable = draw.generalPixel != ShaderId::None && draw.generalPixel != state.pixel;
    const bool waits = draw.waits || (draw.together && canDrawTogether_);
    ID3D12PipelineState* pipeline = FindPipeline(maker, key, waits, isReplaceable, &isComing);
    if (isComing && isReplaceable)
    {
        key.state.pixel = draw.generalPixel;
        pipeline = FindPipeline(maker, key, waits, false, &isComing);
    }
    if (part && part->failed)
        return false;
    if (draw.together)
    {
        hasTogether_ = true;
        if (isComing)
            lacksTogether_ = true;
        isComing |= !canDrawTogether_;
    }
    if (isComing)
        ++(part ? part->drawsLeftOut : drawsLeftOut_);
    if (!pipeline || (draw.together && !canDrawTogether_))
        return true;
    const Shader* vertex = shaders_.Find(state.vertex);
    const Shader* pixel = ReflectOnce(shaders_.Find(key.state.pixel));

    // These may submit the list, so they come before anything of this draw is in it.
    if (part)
        ++part->draws;
    else
    {
        ReserveDescriptors();
        if (partDraws_ >= kDrawsPerPart)
            OpenPart();
        if (draw.tracesRays)
        {
            ReturnStrayed();
            UseBuffer(*raySurfaces_, kShaderRead);
            UseBuffer(*rayWork_, kShaderRead);
        }
        ++partDraws_;
        ++drawSerial_;
    }
    BindSamplers(maker, draw, vertex, pixel);
    maker.copyCount = 0;

    Commands& commands = CommandsOf(maker);
    Bound& bound = maker.bound;

    const FoundTargets targets = FindTargets(maker, draw);
    const bool depthWritten = WritesDepthOrStencil(state);
    for (const RawBinding& binding : draw.memory)
    {
        Buffer* buffer = buffers_.Find(binding.slice.buffer);
        if (buffer && !buffer->fixed)
            buffer->memoryDraw = drawSerial_;
    }

    TextureViews vertexViews;
    TextureViews pixelViews;
    bool depthRead = false;
    for (const TextureBinding& binding : draw.textures)
    {
        const auto kind = static_cast<uint32_t>(binding.view);
        if (binding.slot >= kMaxTextureSlot || kind >= kViewKindCount || (binding.stage == Stage::Pixel && !pixel))
            continue;
        Texture* texture = textures_.Find(binding.texture);
        if (texture && !Fits(texture->desc, binding.view))
            texture = nullptr;
        if (texture)
            NoteRead(*texture);
        if (texture && part)
        {
            part->failed |= maker.IsPartTarget(texture);
            if (!texture->mixed.empty() || !Holds(texture->state, kShaderRead))
                part->textures.push_back(texture);
        }
        else if (texture && texture->targetDraw == drawSerial_)
        {
            if (texture != targets.depth || depthWritten)
                texture = RefreshShadow(*texture);
            else
                depthRead = true;
        }
        else if (texture)
            UseTexture(*texture, kShaderRead);
        const View view = texture ? ViewOf(maker, *texture, binding) : View{};
        (binding.stage == Stage::Vertex ? vertexViews : pixelViews)
            .Set(binding.slot, view.serial ? view : nullViews_[kind]);
    }
    if (part && part->failed)
        return false;
    FillNulls(vertexViews, *vertex);
    if (pixel)
        FillNulls(pixelViews, *pixel);

    // Everything read goes before the buffers written change state, as reads of those are copied first.
    std::array<D3D12_VERTEX_BUFFER_VIEW, kMaxVertexBuffers> vertexBuffers{};
    for (const VertexBufferBinding& binding : draw.vertexBuffers)
    {
        if (binding.slot >= kMaxVertexBuffers)
            continue;
        uint32_t size = 0;
        if (const Buffer* buffer =
                PrepareRead(maker, binding.slice, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, &size))
            vertexBuffers[binding.slot] = {buffer->address + binding.slice.offset, size, binding.stride};
    }
    D3D12_INDEX_BUFFER_VIEW indices = {};
    if (indexed)
    {
        uint32_t size = 0;
        if (const Buffer* buffer = PrepareRead(maker, draw.indices, D3D12_RESOURCE_STATE_INDEX_BUFFER, &size))
            indices.BufferLocation = buffer->address + draw.indices.offset;
        indices.SizeInBytes = size;
        indices.Format = draw.indexSize == 4 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT;
    }

    const bool stages[kStageCount] = {true, pixel != nullptr};
    std::array<D3D12_GPU_VIRTUAL_ADDRESS, kStageCount * kConstantSlots> constants{};
    for (uint32_t i = 0; i < constants.size(); ++i)
    {
        if (!stages[i / kConstantSlots])
            continue;
        const BufferSlice& slice = draw.constants[i / kConstantSlots][i % kConstantSlots];
        uint32_t size = 0;
        const Buffer* buffer = PrepareRead(maker, slice, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, &size);
        constants[i] = buffer ? buffer->address + slice.offset : zeros_->GetGPUVirtualAddress();
    }

    RawTable<kRawSlots> raw;
    raw.filled = vertex->raw;
    for (const RawBinding& binding : draw.raw)
    {
        if (binding.slot < kFirstRawSlot || binding.slot >= kModelVertexSlot)
            continue;
        const uint32_t slot = binding.slot - kFirstRawSlot;
        raw.filled |= 1ull << slot;
        uint32_t size = 0;
        if (Buffer* buffer = PrepareRead(maker, binding.slice, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, &size))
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
        if (!buffer || buffer->fixed || !binding.slice.size || binding.slice.offset >= buffer->size)
            continue;
        if (buffer->barrierDraw != drawSerial_)
        {
            buffer->barrierDraw = drawSerial_;
            NoteWrite(*buffer);
            UseBuffer(*buffer, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        }
        memory.Set(slot, {buffer->resource.Get(), buffer, binding.slice.offset,
                          std::min(binding.slice.size, buffer->size - binding.slice.offset)});
    }

    using List = ID3D12GraphicsCommandList;
    SetTargets(maker, draw, targets, depthRead);
    if (bound.pipeline != pipeline)
    {
        bound.pipeline = pipeline;
        commands.Add([pipeline](List* list, const std::byte*) { SetPipeline(list, pipeline); });
    }
    if (bound.topology != state.topology)
    {
        bound.topology = state.topology;
        commands.Add([topology = static_cast<D3D12_PRIMITIVE_TOPOLOGY>(state.topology)](List* list, const std::byte*)
                     { list->IASetPrimitiveTopology(topology); });
    }

    uint32_t firstChanged = kMaxVertexBuffers;
    uint32_t endChanged = 0;
    for (uint32_t i = 0; i < kMaxVertexBuffers; ++i)
    {
        if (bound.hasVertexBuffers &&
            std::memcmp(&bound.vertexBuffers[i], &vertexBuffers[i], sizeof(D3D12_VERTEX_BUFFER_VIEW)) == 0)
            continue;
        firstChanged = std::min(firstChanged, i);
        endChanged = i + 1;
    }
    bound.hasVertexBuffers = true;
    if (firstChanged < endChanged)
    {
        bound.vertexBuffers = vertexBuffers;
        const uint32_t count = endChanged - firstChanged;
        std::byte* const copy = commands.Add(
            [firstChanged, count](List* list, const std::byte* views)
            { list->IASetVertexBuffers(firstChanged, count, reinterpret_cast<const D3D12_VERTEX_BUFFER_VIEW*>(views)); },
            count * sizeof(D3D12_VERTEX_BUFFER_VIEW));
        std::memcpy(copy, &vertexBuffers[firstChanged], count * sizeof(D3D12_VERTEX_BUFFER_VIEW));
    }
    if (indexed && std::memcmp(&bound.indices, &indices, sizeof(indices)) != 0)
    {
        bound.indices = indices;
        commands.Add([indices](List* list, const std::byte*) { list->IASetIndexBuffer(&indices); });
    }
    for (uint32_t i = 0; i < constants.size(); ++i)
    {
        if (!constants[i] || bound.addresses[i] == constants[i])
            continue;
        bound.addresses[i] = constants[i];
        commands.Add([parameter = kRootConstants + i, address = constants[i]](List* list, const std::byte*)
                     { list->SetGraphicsRootConstantBufferView(parameter, address); });
    }

    const uint64_t forcedRaw = bindingTier_ == D3D12_RESOURCE_BINDING_TIER_1 ? UINT64_MAX : 0;
    const uint64_t forcedMemory = bindingTier_ < D3D12_RESOURCE_BINDING_TIER_3 ? memoryMask : 0;
    BindTextures(maker, kRootVertexTextures, vertexViews, bound.tables.vertexTextures);
    BindTextures(maker, kRootPixelTextures, pixelViews, bound.tables.pixelTextures);
    BindRaw(maker, kRootVertexRaw, raw, forcedRaw, kNullRawTable, bound.tables.raw);
    BindRaw(maker, kRootVertexMemory, memory, forcedMemory, kNullMemoryTable, bound.tables.memory);
    if (part && part->failed)
        return false;
    if (maker.copyCount)
    {
        device_->CopyDescriptors(maker.copyCount, maker.copyDest.data(), nullptr, maker.copyCount,
                                 maker.copySource.data(), nullptr, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    }

    if (!part)
        SetDrawing(true);
    if (draw.tracesRays)
        BindRays(commands);
    if (indexed)
        commands.Add([count = draw.count, instances = draw.instances, first = draw.first,
                      baseVertex = draw.baseVertex](List* list, const std::byte*)
                     { list->DrawIndexedInstanced(count, instances, first, baseVertex, 0); });
    else
        commands.Add([count = draw.count, instances = draw.instances, first = draw.first](List* list, const std::byte*)
                     { list->DrawInstanced(count, instances, first, 0); });
    return true;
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

void D3D12Backend::BeginPicture(int64_t time)
{
    if (isInPicture_)
        return;
    Flush();
    recorder_.BeginPicture(time);
    ++picture_;
    isInPicture_ = true;
    pictureList_ = static_cast<uint32_t>(listSerial_);
}

PictureTexture& D3D12Backend::NoteInPicture(Texture& texture)
{
    if (texture.picture != picture_)
    {
        texture.picture = picture_;
        texture.pictureIndex = pictureTextures_.size();
        const TextureStates states(texture);
        pictureTextures_.push_back(
            {&texture, texture.resource.Get(), texture.SubresourceCount(), states, states});
    }
    return pictureTextures_[texture.pictureIndex];
}

void D3D12Backend::NoteWrite(Texture& texture, bool isWhole)
{
    if (!isInPicture_)
        return;
    PictureTexture& noted = NoteInPicture(texture);
    if (std::exchange(noted.isWritten, true) || (isWhole && texture.readIn != picture_))
        return;
    if (!texture.saved)
        texture.saved = MakeTexture(texture.desc);
    if (!texture.saved)
        return;
    Texture& saved = *texture.saved;
    noted.saved = saved.resource.Get(); // before the next, which may move what's noted
    NoteInPicture(saved);               // also when it can be copied to as it is
    UseTexture(texture, D3D12_RESOURCE_STATE_COPY_SOURCE);
    UseTexture(saved, D3D12_RESOURCE_STATE_COPY_DEST);
    FlushBarriers();
    Record([to = saved.resource.Get(), from = texture.resource.Get()](ID3D12GraphicsCommandList* list, const std::byte*)
           { list->CopyResource(to, from); });
}

// Only what's read before it's written matters, which the first write after a read still finds as it was: the rest is
// written again with the same.
void D3D12Backend::NoteWrite(Buffer& buffer)
{
    if (!isInPicture_ || buffer.savedIn == picture_)
        return;
    const BufferUse use = buffer.use.load(std::memory_order_relaxed);
    if (use.state == D3D12_RESOURCE_STATE_COMMON || (use.state & ~kBufferRead) != 0 ||
        static_cast<int32_t>(use.list - pictureList_) < 0)
        return;
    buffer.savedIn = picture_;
    if (!buffer.saved)
        buffer.saved = MakeBuffer(buffer.size);
    if (!buffer.saved)
        return;
    Buffer& saved = *buffer.saved;
    UseBuffer(buffer, D3D12_RESOURCE_STATE_COPY_SOURCE);
    UseBuffer(saved, D3D12_RESOURCE_STATE_COPY_DEST);
    FlushBarriers();
    CopyBufferPart(saved.resource.Get(), 0, buffer.resource.Get(), 0, buffer.size);
    pictureBuffers_.push_back({buffer.resource.Get(), saved.resource.Get()});
}

void D3D12Backend::NoteRead(Texture& texture) const
{
    if (isInPicture_ && texture.readIn.load(std::memory_order_relaxed) != picture_)
        texture.readIn.store(picture_, std::memory_order_relaxed);
}

PictureDeviceD3D12::Loop D3D12Backend::MakeLoop()
{
    PictureDeviceD3D12::Loop loop;
    const auto change = [&](const PictureTexture& noted, const TextureStates* from, const TextureStates* to,
                            D3D12_RESOURCE_STATES other)
    {
        const auto stateOf = [&](const TextureStates* states, uint32_t i)
        { return !states ? other : states->mixed.empty() ? states->state : states->mixed[i]; };
        const bool isMixed = (from && !from->mixed.empty()) || (to && !to->mixed.empty());
        for (uint32_t i = 0; i < (isMixed ? noted.subresources : 1); ++i)
        {
            if (stateOf(from, i) != stateOf(to, i))
                Transition(noted.resource, isMixed ? i : D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, stateOf(from, i),
                           stateOf(to, i));
        }
    };
    std::vector<ID3D12Resource*> sources;
    for (PictureTexture& noted : pictureTextures_)
    {
        if (noted.texture)
            noted.end = TextureStates(*noted.texture);
        if (!noted.saved)
            continue;
        loop.copies.push_back({noted.resource, noted.saved});
        sources.push_back(noted.saved);
    }
    const auto useOf = [&](const PictureTexture& noted)
    {
        if (noted.saved)
            return D3D12_RESOURCE_STATE_COPY_DEST;
        const bool isSource = std::find(sources.begin(), sources.end(), noted.resource) != sources.end();
        return isSource ? D3D12_RESOURCE_STATE_COPY_SOURCE : D3D12_RESOURCE_STATE_COMMON;
    };

    for (const PictureTexture& noted : pictureTextures_)
    {
        if (const D3D12_RESOURCE_STATES use = useOf(noted); use != D3D12_RESOURCE_STATE_COMMON)
            change(noted, &noted.end, nullptr, use);
        else
            change(noted, &noted.end, &noted.start, use);
    }
    loop.before = std::exchange(barriers_, {});
    for (const PictureTexture& noted : pictureTextures_)
    {
        if (const D3D12_RESOURCE_STATES use = useOf(noted); use != D3D12_RESOURCE_STATE_COMMON)
            change(noted, nullptr, &noted.start, use);
    }
    loop.after = std::exchange(barriers_, {});
    loop.copies.insert(loop.copies.end(), pictureBuffers_.begin(), pictureBuffers_.end());
    pictureTextures_.clear();
    pictureBuffers_.clear();
    return loop;
}

void D3D12Backend::BackBufferSize(uint32_t* width, uint32_t* height)
{
    const Texture* texture = textures_.Find(image_);
    *width = texture ? texture->desc.width : 1;
    *height = texture ? texture->desc.height : 1;
}

void D3D12Backend::Present(uint32_t syncInterval, int64_t showAt)
{
    Texture* const image = textures_.Find(image_);
    if (image)
    {
        UseTexture(*image, D3D12_RESOURCE_STATE_COPY_SOURCE);
        FlushBarriers();
    }
    Submit();
    EndTogether();
    PictureDeviceD3D12::Loop loop = MakeLoop();
    isInPicture_ = false;
    const bool tear = !syncInterval && (swapChainFlags_ & DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING);
    if (image)
    {
        recorder_.Present({{std::min(syncInterval, 4u), showAt},
                           swapChain_.Get(),
                           tear ? static_cast<UINT>(DXGI_PRESENT_ALLOW_TEARING) : 0,
                           image->resource.Get(),
                           std::move(loop)});
    }

    // Keeps the CPU from running more than kFramesInFlight frames ahead, the next one included.
    Signal();
    frameFences_[frame_] = lastFence_;
    frame_ = (frame_ + 1) % kFramesInFlight;
    WaitUntilComplete(frameFences_[frame_]);
    Collect();
}

void D3D12Backend::Resize(uint32_t width, uint32_t height)
{
    if (!width || !height)
        return;
    recorder_.DropLater();
    WaitIdle();
    DestroyTexture(image_);
    Collect();
    swapChain_->ResizeBuffers(kBackBufferCount, width, height, static_cast<DXGI_FORMAT>(kBackBufferFormat),
                              swapChainFlags_);
    CreateImage();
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
